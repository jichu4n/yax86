#include "sdcard.h"

#include <string.h>

#include "board.h"
#include "console.h"
#include "display.h"
#include "driver/sdspi_host.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "sd_protocol_defs.h"
#include "sdmmc_cmd.h"

enum {
  // The SPI clock once the card is up; it is brought up at 400kHz. SD's
  // default speed limit is 25MHz, and SPI2's clock divides to 20MHz evenly.
  kCardClockKhz = 20000,
  kSectorSize = 512,
  // Sectors read at a time in the read test.
  kTestChunkSectors = 16,
};

static const char* const kStateNames[] = {
    "not_started", "no_card", "error", "ready"};

static sdmmc_card_t g_card;
// Written on the startup task, while the emulator's reads it for the report.
static portMUX_TYPE g_info_lock = portMUX_INITIALIZER_UNLOCKED;
static SdcardInfo g_info;
// Read into by DMA, so in internal RAM and word aligned.
static uint8_t g_buffer[kTestChunkSectors * kSectorSize]
    __attribute__((aligned(4)));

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
  return g_info;
}

void SdcardRunReadTest(void) {
  if (g_info.state != kSdcardReady) {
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
  STARTUP_INFO(
      "sdcard_read_test", Y_LOG_UINT("bytes", kSdcardTestBytes),
      Y_LOG_UINT("us", read_us), Y_LOG_UINT("frames_drawn", frames_drawn));
}

SdcardInfo SdcardGetInfo(void) {
  taskENTER_CRITICAL(&g_info_lock);
  const SdcardInfo info = g_info;
  taskEXIT_CRITICAL(&g_info_lock);
  return info;
}

const char* SdcardStateName(SdcardState state) { return kStateNames[state]; }
