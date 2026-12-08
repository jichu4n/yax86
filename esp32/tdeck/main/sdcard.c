#include "sdcard.h"

#include <string.h>

#include "board.h"
#include "console.h"
#include "display.h"
#include "driver/sdspi_host.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"
#include "ff.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sd_protocol_defs.h"
#include "sdmmc_cmd.h"
#include "shared/fs/fs_fatfs.h"

enum {
  // The SPI clock once the card is up; it is brought up at 400kHz. SD's
  // default speed limit is 25MHz, and SPI2's clock divides to 20MHz evenly.
  kCardClockKhz = 20000,
  kSectorSize = kSdcardBlockSize,
  // Sectors read at a time in the read test and VM file copies.
  kTestChunkSectors = 8,
  // Sectors bounced at a time for non-DMA or unaligned buffers (matches
  // TinyUSB's 4 KB MSC bulk buffer).
  kBounceChunkSectors = 8,
};

static const char* const kStateNames[] = {
    "not_started", "no_card", "error", "ready"};

static sdmmc_card_t g_card;
static FATFS g_volume;
// Written on the startup task, while the emulator's reads it for the report.
static portMUX_TYPE g_info_lock = portMUX_INITIALIZER_UNLOCKED;
static SdcardInfo g_info;
static volatile bool g_is_read_test_active;
// DMA-capable transfer buffer shared by the startup read test and
// SdcardGetTransferBuffer() (Manage VMs file copies); never used for bouncing.
static uint8_t g_buffer[kTestChunkSectors * kSectorSize]
    __attribute__((aligned(4)));
// Dedicated DMA bounce buffer for SdcardReadBlocks() / SdcardWriteBlocks() so
// bouncing PSRAM or unaligned buffers can never overwrite g_buffer in place.
static uint8_t g_bounce[kBounceChunkSectors * kSectorSize]
    __attribute__((aligned(4)));

static bool CountRootEntry(const FILINFO* info, void* context) {
  (void)info;
  uint16_t* count = context;
  if (*count < UINT16_MAX) {
    ++(*count);
  }
  return true;
}

SdcardInfo SdcardStart(void) {
  if (sdspi_host_init() != ESP_OK) {
    g_info.state = kSdcardError;
    return g_info;
  }
  sdspi_device_config_t device = SDSPI_DEVICE_CONFIG_DEFAULT();
  device.host_id = SPI2_HOST;
  device.gpio_cs = kBoardSdCsPin;
  sdspi_dev_handle_t handle;
  if (sdspi_host_init_device(&device, &handle) != ESP_OK) {
    g_info.state = kSdcardError;
    return g_info;
  }
  sdmmc_host_t host = SDSPI_HOST_DEFAULT();
  host.slot = handle;
  host.max_freq_khz = kCardClockKhz;
  const esp_err_t error = sdmmc_card_init(&host, &g_card);
  if (error != ESP_OK) {
    // A slot with no card answers nothing, which times out.
    g_info.state = error == ESP_ERR_TIMEOUT ? kSdcardNoCard : kSdcardError;
    return g_info;
  }
  memcpy(g_info.name, g_card.cid.name, sizeof(g_info.name) - 1);
  g_info.is_sdhc = (g_card.ocr & SD_OCR_SDHC_CAP) != 0;
  g_info.num_sectors = (uint32_t)g_card.csd.capacity;
  g_info.clock_khz = (uint32_t)g_card.real_freq_khz;

  if (sdmmc_read_sectors(&g_card, g_buffer, 0, 1) != ESP_OK) {
    g_info.state = kSdcardError;
    return g_info;
  }
  g_info.has_boot_signature =
      g_buffer[kSectorSize - 2] == 0x55 && g_buffer[kSectorSize - 1] == 0xAA;
  g_info.state = kSdcardReady;

  const FRESULT mounted = f_mount(&g_volume, "", 1);
  if (mounted == FR_OK) {
    g_info.is_fatfs_mounted = true;
    uint16_t count = 0;
    if (FSListFolder("", CountRootEntry, &count) == FR_OK) {
      g_info.num_root_entries = count;
    }
  } else {
    STARTUP_WARN(
        "sdcard_mount_failed", Y_LOG_UINT("fresult", mounted),
        Y_LOG_STRING("error", FSDescribeResult(mounted)));
  }
  return g_info;
}

bool SdcardIsReady(void) { return g_info.state == kSdcardReady; }

void SdcardUnmount(void) {
  if (!g_info.is_fatfs_mounted) {
    return;
  }
  f_mount(NULL, "", 0);
  taskENTER_CRITICAL(&g_info_lock);
  g_info.is_fatfs_mounted = false;
  taskEXIT_CRITICAL(&g_info_lock);
}

bool SdcardRemount(void) {
  if (g_info.state != kSdcardReady) {
    return false;
  }
  if (g_info.is_fatfs_mounted) {
    return true;
  }
  const FRESULT mounted = f_mount(&g_volume, "", 1);
  if (mounted != FR_OK) {
    STARTUP_WARN(
        "sdcard_remount_failed", Y_LOG_UINT("fresult", mounted),
        Y_LOG_STRING("error", FSDescribeResult(mounted)));
    return false;
  }
  uint16_t count = 0;
  if (FSListFolder("", CountRootEntry, &count) != FR_OK) {
    count = 0;
  }
  taskENTER_CRITICAL(&g_info_lock);
  g_info.is_fatfs_mounted = true;
  g_info.num_root_entries = count;
  taskEXIT_CRITICAL(&g_info_lock);
  return true;
}

static bool IsDmaSafe(const void* buffer) {
  return esp_ptr_dma_capable(buffer) && (((uintptr_t)buffer & 3u) == 0);
}

bool SdcardReadBlocks(uint32_t sector, uint8_t* buffer, uint32_t count) {
  if (g_info.state != kSdcardReady) {
    return false;
  }
  if (IsDmaSafe(buffer)) {
    return sdmmc_read_sectors(&g_card, buffer, sector, count) == ESP_OK;
  }
  // Bounce PSRAM or unaligned buffers through g_bounce for SPI DMA.
  uint32_t done = 0;
  while (done < count) {
    const uint32_t chunk = (count - done) < kBounceChunkSectors
                               ? (count - done)
                               : kBounceChunkSectors;
    if (sdmmc_read_sectors(&g_card, g_bounce, sector + done, chunk) != ESP_OK) {
      return false;
    }
    memcpy(
        buffer + (size_t)done * kSectorSize, g_bounce,
        (size_t)chunk * kSectorSize);
    done += chunk;
  }
  return true;
}

bool SdcardWriteBlocks(uint32_t sector, const uint8_t* buffer, uint32_t count) {
  if (g_info.state != kSdcardReady) {
    return false;
  }
  if (IsDmaSafe(buffer)) {
    return sdmmc_write_sectors(&g_card, buffer, sector, count) == ESP_OK;
  }
  uint32_t done = 0;
  while (done < count) {
    const uint32_t chunk = (count - done) < kBounceChunkSectors
                               ? (count - done)
                               : kBounceChunkSectors;
    memcpy(
        g_bounce, buffer + (size_t)done * kSectorSize,
        (size_t)chunk * kSectorSize);
    if (sdmmc_write_sectors(&g_card, g_bounce, sector + done, chunk) !=
        ESP_OK) {
      return false;
    }
    done += chunk;
  }
  return true;
}

void SdcardBeginReadTest(void) {
  __atomic_store_n(&g_is_read_test_active, true, __ATOMIC_RELEASE);
}

void SdcardRunReadTest(void) {
  if (g_info.state != kSdcardReady) {
    __atomic_store_n(&g_is_read_test_active, false, __ATOMIC_RELEASE);
    return;
  }
  const uint32_t frames_before = DisplayGetStats().num_frames_drawn;
  const int64_t start_us = esp_timer_get_time();
  for (uint32_t sector = 0; sector < kSdcardTestBytes / kSectorSize;
       sector += kTestChunkSectors) {
    if (sdmmc_read_sectors(&g_card, g_buffer, sector, kTestChunkSectors) !=
        ESP_OK) {
      taskENTER_CRITICAL(&g_info_lock);
      g_info.state = kSdcardError;
      taskEXIT_CRITICAL(&g_info_lock);
      __atomic_store_n(&g_is_read_test_active, false, __ATOMIC_RELEASE);
      STARTUP_ERROR("sdcard_read_test_failed", Y_LOG_UINT("sector", sector));
      return;
    }
  }
  const uint32_t frames_drawn =
      DisplayGetStats().num_frames_drawn - frames_before;
  const uint32_t read_us = (uint32_t)(esp_timer_get_time() - start_us);
  taskENTER_CRITICAL(&g_info_lock);
  g_info.test_frames_drawn = frames_drawn;
  g_info.test_read_us = read_us;
  taskEXIT_CRITICAL(&g_info_lock);
  __atomic_store_n(&g_is_read_test_active, false, __ATOMIC_RELEASE);
  STARTUP_INFO(
      "sdcard_read_test", Y_LOG_UINT("bytes", kSdcardTestBytes),
      Y_LOG_UINT("us", read_us), Y_LOG_UINT("frames_drawn", frames_drawn));
}

void SdcardWaitReadTest(void) {
  while (__atomic_load_n(&g_is_read_test_active, __ATOMIC_ACQUIRE)) {
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

uint8_t* SdcardGetTransferBuffer(uint32_t* size) {
  if (size != NULL) {
    *size = sizeof(g_buffer);
  }
  return g_buffer;
}

SdcardInfo SdcardGetInfo(void) {
  taskENTER_CRITICAL(&g_info_lock);
  const SdcardInfo info = g_info;
  taskEXIT_CRITICAL(&g_info_lock);
  return info;
}

const char* SdcardStateName(SdcardState state) { return kStateNames[state]; }
