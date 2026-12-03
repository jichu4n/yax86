#include "lcd.h"

#include "board.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_st7789.h"
#include "freertos/FreeRTOS.h"
#include "esp_rom_sys.h"
#include "freertos/semphr.h"

enum {
  // The rate Meshtastic drives this panel at. Untried above.
  kLcdPixelClockHz = 40 * 1000 * 1000,
  // Rows sent in one DMA transfer.
  kLcdBandRows = 40,
  kLcdQueueDepth = 4,

  // The backlight's driver steps down a level, wrapping from the dimmest to
  // the brightest, on each low then high pulse, and turns off when held low.
  // LilyGO pulses with no delay at all; a microsecond each way is well inside
  // the short pulses such drivers count, and well short of the low time that
  // turns them off.
  kBacklightPulseUs = 1,
  // How long held low turns it off, and how long it takes to come on, from
  // LilyGO's examples/UnitTest.
  kBacklightOffMs = 3,
  kBacklightOnUs = 30,
};

static esp_lcd_panel_handle_t g_panel;
// The backlight's level now, 0 off, and the level it is set to come on at.
static uint8_t g_backlight;
static uint8_t g_backlight_setting = kLcdMaxBacklight;
static SemaphoreHandle_t g_done;
static StaticSemaphore_t g_done_storage;

static bool OnTransferDone(
    esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t* event,
    void* context) {
  (void)io;
  (void)event;
  (void)context;
  BaseType_t should_yield = pdFALSE;
  xSemaphoreGiveFromISR(g_done, &should_yield);
  return should_yield == pdTRUE;
}

// Queue rows [first_row, end_row), at most kLcdBandRows of them, from pixels,
// which holds those rows alone. Its transfer gives g_done when it is over.
static void SendBand(
    const uint16_t* pixels, uint16_t first_row, uint16_t end_row) {
  esp_lcd_panel_draw_bitmap(g_panel, 0, first_row, kLcdWidth, end_row, pixels);
}

// Bring the backlight to a level, 0 for off, by the driver's pulses.
static void DriveBacklight(uint8_t level) {
  if (level == 0) {
    gpio_set_level(kBoardLcdBacklightPin, 0);
    vTaskDelay(pdMS_TO_TICKS(kBacklightOffMs));
    g_backlight = 0;
    return;
  }
  if (g_backlight == 0) {
    gpio_set_level(kBoardLcdBacklightPin, 1);
    esp_rom_delay_us(kBacklightOnUs);
    g_backlight = kLcdMaxBacklight;
  }
  // Each pulse is one level down, so going up wraps round past the dimmest.
  const uint8_t num_pulses =
      (uint8_t)((g_backlight - level + kLcdMaxBacklight) % kLcdMaxBacklight);
  if (num_pulses == 0) {
    return;
  }
  // With interrupts off, so that none holds the pin low long enough to turn
  // the backlight off: 16 pulses take 32us.
  static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
  taskENTER_CRITICAL(&lock);
  for (uint8_t i = 0; i < num_pulses; ++i) {
    gpio_set_level(kBoardLcdBacklightPin, 0);
    esp_rom_delay_us(kBacklightPulseUs);
    gpio_set_level(kBoardLcdBacklightPin, 1);
    esp_rom_delay_us(kBacklightPulseUs);
  }
  taskEXIT_CRITICAL(&lock);
  g_backlight = level;
}

void LcdInit(const uint16_t* frame) {
  g_done = xSemaphoreCreateCountingStatic(
      kLcdQueueDepth * 8, 0, &g_done_storage);
  const spi_bus_config_t bus = {
      .sclk_io_num = kBoardLcdSckPin,
      .mosi_io_num = kBoardLcdMosiPin,
      .miso_io_num = kBoardLcdMisoPin,
      .quadwp_io_num = -1,
      .quadhd_io_num = -1,
      .max_transfer_sz = kLcdWidth * kLcdBandRows * sizeof(uint16_t),
  };
  ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
  const esp_lcd_panel_io_spi_config_t io_config = {
      .cs_gpio_num = kBoardLcdCsPin,
      .dc_gpio_num = kBoardLcdDcPin,
      .spi_mode = 0,
      .pclk_hz = kLcdPixelClockHz,
      .trans_queue_depth = kLcdQueueDepth,
      .on_color_trans_done = OnTransferDone,
      .lcd_cmd_bits = 8,
      .lcd_param_bits = 8,
  };
  esp_lcd_panel_io_handle_t io;
  ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(
      (esp_lcd_spi_bus_handle_t)SPI2_HOST, &io_config, &io));
  const esp_lcd_panel_dev_config_t panel_config = {
      .reset_gpio_num = -1,
      .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
      .bits_per_pixel = 16,
  };
  ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &panel_config, &g_panel));
  esp_lcd_panel_reset(g_panel);
  esp_lcd_panel_init(g_panel);
  // Landscape: the axes swapped and X mirrored. The panel's colors are
  // inverted as it comes up. Both checked by eye on the device.
  esp_lcd_panel_swap_xy(g_panel, true);
  esp_lcd_panel_mirror(g_panel, true, false);
  esp_lcd_panel_invert_color(g_panel, true);

  // From the caller's frame rather than a buffer of its own: internal RAM is
  // too short to hold one for a single clear.
  LcdDrawRows(frame, 0, kLcdHeight);
  esp_lcd_panel_disp_on_off(g_panel, true);
  gpio_set_direction(kBoardLcdBacklightPin, GPIO_MODE_OUTPUT);
  gpio_set_level(kBoardLcdBacklightPin, 0);
  vTaskDelay(pdMS_TO_TICKS(kBacklightOffMs));
  DriveBacklight(g_backlight_setting);
}

void LcdSetPower(bool is_on) {
  if (is_on) {
    esp_lcd_panel_disp_sleep(g_panel, false);
    esp_lcd_panel_disp_on_off(g_panel, true);
    DriveBacklight(g_backlight_setting);
  } else {
    DriveBacklight(0);
    esp_lcd_panel_disp_on_off(g_panel, false);
    esp_lcd_panel_disp_sleep(g_panel, true);
  }
}

void LcdSetBacklight(uint8_t level) {
  if (level < 1) {
    level = 1;
  } else if (level > kLcdMaxBacklight) {
    level = kLcdMaxBacklight;
  }
  g_backlight_setting = level;
  if (g_backlight != 0) {
    DriveBacklight(level);
  }
}

void LcdDrawRows(const uint16_t* frame, uint16_t first_row, uint16_t end_row) {
  uint8_t num_transfers = 0;
  for (uint16_t row = first_row; row < end_row; row += kLcdBandRows) {
    const uint16_t band_end =
        row + kLcdBandRows < end_row ? row + kLcdBandRows : end_row;
    SendBand(frame + (size_t)row * kLcdWidth, row, band_end);
    ++num_transfers;
  }
  for (uint8_t i = 0; i < num_transfers; ++i) {
    xSemaphoreTake(g_done, portMAX_DELAY);
  }
}
