#include "usb_storage.h"

#include <string.h>

#include "console.h"
#include "esp_attr.h"
#include "esp_private/usb_phy.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdcard.h"
#include "tusb.h"

enum {
  kSenseNotReady = SCSI_SENSE_NOT_READY,
  kSenseMediumNotPresent = 0x3A,
  kSenseUnitAttention = SCSI_SENSE_UNIT_ATTENTION,
  kSenseMediumChanged = 0x28,
  kSenseIllegalRequest = SCSI_SENSE_ILLEGAL_REQUEST,
  kSenseInvalidCommand = 0x20,
  kSenseOutOfRange = 0x21,
  kSenseMediumError = SCSI_SENSE_MEDIUM_ERROR,
  kSenseReadError = 0x11,
  kSenseWriteError = 0x0C,
  kCommandSynchronizeCache10 = 0x35,

  // Settle time after tud_disconnect() so the host sees the bus detach before
  // switching the PHY back to USB Serial/JTAG.
  kDisconnectSettleMs = 25,
  // Bounded wait when draining console output over CDC so logs never hang if
  // no host has the CDC port open. ConsoleWriteLine() holds g_write_lock
  // across this wait, so other tasks' log lines can stall up to this long if a
  // host opens CDC without reading — acceptable while in launcher mode.
  kCDCWriteTimeoutMs = 200,
  // Staging ring in PSRAM so DisplayTask (e.g. screenshot lines) never touches
  // TinyUSB from another task; g_owner_task drains it into tud_cdc_write().
  kCDCRingSize = 4096,
};

static const char kVendor[] = "yax86   ";
static const char kProduct[] = "T-Deck SD       ";
static const char kRevision[] = "1.0 ";

static usb_phy_handle_t g_otg_phy;
static usb_phy_handle_t g_jtag_phy;
static TaskHandle_t g_owner_task;
static volatile bool g_is_exporting;
static DiskImage* g_image;
static bool g_did_change;
static USBStorageStats g_stats;

static portMUX_TYPE g_cdc_ring_lock = portMUX_INITIALIZER_UNLOCKED;
EXT_RAM_BSS_ATTR static uint8_t g_cdc_ring[kCDCRingSize];
static size_t g_cdc_ring_head;
static size_t g_cdc_ring_tail;
static size_t g_cdc_ring_used;

static void DrainCDCRing(void) {
  if (!g_is_exporting || !tud_cdc_connected()) {
    return;
  }
  for (;;) {
    uint8_t chunk[64];
    size_t n = 0;
    const uint32_t avail = tud_cdc_write_available();
    if (avail == 0) {
      tud_cdc_write_flush();
      return;
    }
    const size_t limit = avail < sizeof(chunk) ? (size_t)avail : sizeof(chunk);
    taskENTER_CRITICAL(&g_cdc_ring_lock);
    while (n < limit && g_cdc_ring_used > 0) {
      chunk[n++] = g_cdc_ring[g_cdc_ring_head];
      g_cdc_ring_head = (g_cdc_ring_head + 1) % kCDCRingSize;
      --g_cdc_ring_used;
    }
    taskEXIT_CRITICAL(&g_cdc_ring_lock);
    if (n == 0) {
      return;
    }
    tud_cdc_write(chunk, (uint32_t)n);
    tud_cdc_write_flush();
  }
}

static bool HasCDCRingData(void) {
  taskENTER_CRITICAL(&g_cdc_ring_lock);
  const bool has = g_cdc_ring_used > 0;
  taskEXIT_CRITICAL(&g_cdc_ring_lock);
  return has;
}

static void WriteCDCChunk(const uint8_t* data, size_t length) {
  const bool is_owner = xTaskGetCurrentTaskHandle() == g_owner_task;
  const int64_t deadline_us =
      esp_timer_get_time() + (int64_t)kCDCWriteTimeoutMs * 1000;
  size_t offset = 0;
  while (offset < length && g_is_exporting) {
    if (is_owner) {
      DrainCDCRing();
      const uint32_t avail = tud_cdc_write_available();
      if (avail > 0) {
        const uint32_t chunk =
            (length - offset) < avail ? (uint32_t)(length - offset) : avail;
        offset += tud_cdc_write(data + offset, chunk);
        tud_cdc_write_flush();
        continue;
      }
      tud_task_ext(0, false);
      if (!tud_cdc_connected() || esp_timer_get_time() >= deadline_us) {
        return;
      }
      vTaskDelay(1);
    } else {
      size_t pushed = 0;
      taskENTER_CRITICAL(&g_cdc_ring_lock);
      while (offset + pushed < length && g_cdc_ring_used < kCDCRingSize) {
        g_cdc_ring[g_cdc_ring_tail] = data[offset + pushed];
        g_cdc_ring_tail = (g_cdc_ring_tail + 1) % kCDCRingSize;
        ++g_cdc_ring_used;
        ++pushed;
      }
      taskEXIT_CRITICAL(&g_cdc_ring_lock);
      offset += pushed;
      if (offset < length) {
        if (esp_timer_get_time() >= deadline_us) {
          return;
        }
        vTaskDelay(1);
      }
    }
  }
}

static void WriteConsoleCDC(const char* line, size_t length) {
  if (!g_is_exporting) {
    return;
  }
  if (xTaskGetCurrentTaskHandle() == g_owner_task && !tud_cdc_connected()) {
    return;
  }
  WriteCDCChunk((const uint8_t*)line, length);
  const uint8_t newline = '\n';
  WriteCDCChunk(&newline, 1);
}

static int ReadConsoleByteCDC(void) {
  if (!g_is_exporting || xTaskGetCurrentTaskHandle() != g_owner_task) {
    return -1;
  }
  if (tud_cdc_available() == 0) {
    return -1;
  }
  uint8_t byte = 0;
  return tud_cdc_read(&byte, 1) == 1 ? (int)byte : -1;
}

static void RestoreSerialJtagPhy(void) {
  if (g_jtag_phy == NULL) {
    const usb_phy_config_t jtag_cfg = {
        .controller = USB_PHY_CTRL_SERIAL_JTAG,
        .target = USB_PHY_TARGET_INT,
    };
    (void)usb_new_phy(&jtag_cfg, &g_jtag_phy);
  }
  ConsoleRestoreSerialJtag();
}

static bool StartOTG(DiskImage* image) {
  if (g_is_exporting) {
    return true;
  }
  g_owner_task = xTaskGetCurrentTaskHandle();
  g_image = image;
  g_stats = (USBStorageStats){
      .is_exporting = true,
      .image_path = image != NULL ? image->path : NULL,
  };
  g_did_change = true;
  taskENTER_CRITICAL(&g_cdc_ring_lock);
  g_cdc_ring_head = 0;
  g_cdc_ring_tail = 0;
  g_cdc_ring_used = 0;
  taskEXIT_CRITICAL(&g_cdc_ring_lock);

  ConsoleSetTransport(WriteConsoleCDC, ReadConsoleByteCDC);

  if (g_jtag_phy != NULL) {
    (void)usb_del_phy(g_jtag_phy);
    g_jtag_phy = NULL;
  }

  const usb_phy_config_t otg_cfg = {
      .controller = USB_PHY_CTRL_OTG,
      .target = USB_PHY_TARGET_INT,
      .otg_mode = USB_OTG_MODE_DEVICE,
      .otg_speed = USB_PHY_SPEED_FULL,
  };
  if (usb_new_phy(&otg_cfg, &g_otg_phy) != ESP_OK) {
    g_stats.is_exporting = false;
    g_image = NULL;
    RestoreSerialJtagPhy();
    return false;
  }

  const tusb_rhport_init_t rh_init = {
      .role = TUSB_ROLE_DEVICE,
      .speed = TUSB_SPEED_FULL,
  };
  if (!tusb_rhport_init(0, &rh_init)) {
    (void)usb_del_phy(g_otg_phy);
    g_otg_phy = NULL;
    g_stats.is_exporting = false;
    g_image = NULL;
    RestoreSerialJtagPhy();
    return false;
  }

  g_is_exporting = true;
  return true;
}

bool UsbStorageExportCard(void) { return StartOTG(NULL); }

bool UsbStorageExportImage(DiskImage* image) { return StartOTG(image); }

void UsbStorageStopExporting(void) {
  if (!g_is_exporting) {
    return;
  }
  g_is_exporting = false;
  g_stats.is_exporting = false;
  g_image = NULL;

  tud_disconnect();
  vTaskDelay(pdMS_TO_TICKS(kDisconnectSettleMs));
  tud_deinit(0);

  if (g_otg_phy != NULL) {
    (void)usb_del_phy(g_otg_phy);
    g_otg_phy = NULL;
  }
  RestoreSerialJtagPhy();
}

bool UsbStorageIsExporting(void) { return g_is_exporting; }

void UsbStoragePoll(uint32_t max_ms) {
  if (!g_is_exporting) {
    return;
  }
  const int64_t deadline_us = esp_timer_get_time() + (int64_t)max_ms * 1000;
  for (;;) {
    DrainCDCRing();
    const int64_t remaining_us = deadline_us - esp_timer_get_time();
    if (remaining_us <= 0) {
      tud_task_ext(0, false);
      DrainCDCRing();
      return;
    }
    const uint32_t wait_ms =
        HasCDCRingData() ? 1 : (uint32_t)((remaining_us + 999) / 1000);
    tud_task_ext(wait_ms, false);
    DrainCDCRing();
    if (tud_cdc_available() > 0) {
      return;
    }
  }
}

USBStorageStats UsbStorageGetStats(void) {
  USBStorageStats stats = g_stats;
  stats.is_exporting = g_is_exporting;
  stats.image_path = g_is_exporting && g_image != NULL ? g_image->path : NULL;
  stats.is_connected = g_is_exporting && tud_mounted();
  return stats;
}

static bool IsPresent(void) { return g_is_exporting && !g_stats.was_ejected; }

static uint32_t NumBlocks(void) {
  if (g_image != NULL) {
    return g_image->size / kSdcardBlockSize;
  }
  return SdcardGetInfo().num_sectors;
}

// SdcardReadBlocks() / SdcardWriteBlocks() bounce PSRAM buffers through the
// internal DMA-capable transfer buffer automatically.
static bool ReadBlocks(uint32_t lba, uint8_t* data, uint32_t num_blocks) {
  if (g_image == NULL) {
    return SdcardReadBlocks(lba, data, num_blocks);
  }
  return DiskImageReadSectors(g_image, lba, data, num_blocks);
}

static bool WriteBlocks(
    uint32_t lba, const uint8_t* data, uint32_t num_blocks) {
  if (g_image == NULL) {
    return SdcardWriteBlocks(lba, data, num_blocks);
  }
  return DiskImageWriteSectors(g_image, lba, data, num_blocks);
}

void tud_msc_inquiry_cb(
    uint8_t lun, uint8_t vendor_id[8], uint8_t product_id[16],
    uint8_t product_rev[4]) {
  (void)lun;
  memcpy(vendor_id, kVendor, sizeof(kVendor) - 1);
  memcpy(product_id, kProduct, sizeof(kProduct) - 1);
  memcpy(product_rev, kRevision, sizeof(kRevision) - 1);
}

bool tud_msc_test_unit_ready_cb(uint8_t lun) {
  if (!IsPresent()) {
    tud_msc_set_sense(lun, kSenseNotReady, kSenseMediumNotPresent, 0);
    return false;
  }
  if (g_did_change) {
    g_did_change = false;
    tud_msc_set_sense(lun, kSenseUnitAttention, kSenseMediumChanged, 0);
    return false;
  }
  g_stats.was_seen = true;
  return true;
}

void tud_msc_capacity_cb(
    uint8_t lun, uint32_t* block_count, uint16_t* block_size) {
  (void)lun;
  *block_count = IsPresent() ? NumBlocks() : 0;
  *block_size = kSdcardBlockSize;
}

bool tud_msc_start_stop_cb(
    uint8_t lun, uint8_t power_condition, bool start, bool load_eject) {
  (void)lun;
  (void)power_condition;
  if (load_eject && !start && g_is_exporting) {
    g_stats.was_ejected = true;
  }
  return true;
}

static bool CheckTransfer(
    uint8_t lun, uint32_t lba, uint32_t offset, uint32_t bufsize) {
  if (!IsPresent()) {
    tud_msc_set_sense(lun, kSenseNotReady, kSenseMediumNotPresent, 0);
    return false;
  }
  const uint32_t num_blocks = bufsize / kSdcardBlockSize;
  const uint32_t total = NumBlocks();
  if (offset != 0 || bufsize % kSdcardBlockSize != 0 || lba >= total ||
      num_blocks > total - lba) {
    tud_msc_set_sense(lun, kSenseIllegalRequest, kSenseOutOfRange, 0);
    ++g_stats.num_errors;
    return false;
  }
  return true;
}

int32_t tud_msc_read10_cb(
    uint8_t lun, uint32_t lba, uint32_t offset, void* buffer,
    uint32_t bufsize) {
  if (!CheckTransfer(lun, lba, offset, bufsize)) {
    return -1;
  }
  const uint32_t num_blocks = bufsize / kSdcardBlockSize;
  const int64_t start_us = esp_timer_get_time();
  const bool was_read = ReadBlocks(lba, (uint8_t*)buffer, num_blocks);
  g_stats.read_us += (uint64_t)(esp_timer_get_time() - start_us);
  if (!was_read) {
    tud_msc_set_sense(lun, kSenseMediumError, kSenseReadError, 0);
    ++g_stats.num_errors;
    return -1;
  }
  g_stats.num_blocks_read += num_blocks;
  return (int32_t)bufsize;
}

int32_t tud_msc_write10_cb(
    uint8_t lun, uint32_t lba, uint32_t offset, uint8_t* buffer,
    uint32_t bufsize) {
  if (!CheckTransfer(lun, lba, offset, bufsize)) {
    return -1;
  }
  const uint32_t num_blocks = bufsize / kSdcardBlockSize;
  const int64_t start_us = esp_timer_get_time();
  const bool was_written = WriteBlocks(lba, buffer, num_blocks);
  g_stats.write_us += (uint64_t)(esp_timer_get_time() - start_us);
  if (!was_written) {
    tud_msc_set_sense(lun, kSenseMediumError, kSenseWriteError, 0);
    ++g_stats.num_errors;
    return -1;
  }
  g_stats.num_blocks_written += num_blocks;
  return (int32_t)bufsize;
}

int32_t tud_msc_scsi_cb(
    uint8_t lun, uint8_t const scsi_cmd[16], void* buffer, uint16_t bufsize) {
  (void)buffer;
  (void)bufsize;
  switch (scsi_cmd[0]) {
    case SCSI_CMD_PREVENT_ALLOW_MEDIUM_REMOVAL:
      return 0;
    case kCommandSynchronizeCache10:
      return 0;
    default:
      tud_msc_set_sense(lun, kSenseIllegalRequest, kSenseInvalidCommand, 0);
      return -1;
  }
}
