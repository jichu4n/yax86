#include "display_power.h"

#include "console.h"
#include "display.h"
#include "esp_timer.h"
#include "lcd.h"

static bool g_is_display_on = true;
static uint16_t g_display_timeout_s = kCardSettingsDefaultDisplayTimeout;
static uint8_t g_display_backlight = kLcdMaxBacklight;
static uint8_t g_keyboard_backlight;
static int64_t g_last_key_us;
static uint64_t g_waking_keys;

void DisplayPowerApplySettings(const Settings* settings) {
  g_display_timeout_s = settings->display_timeout;
  g_display_backlight = settings->display_backlight;
  g_keyboard_backlight = settings->keyboard_backlight;
  g_last_key_us = esp_timer_get_time();
}

void DisplayPowerResetTimer(void) { g_last_key_us = esp_timer_get_time(); }

void DisplayPowerSetOn(bool is_on, YLogger* logger) {
  g_is_display_on = is_on;
  DisplaySetPower(is_on);
  KeyboardSetBacklight(is_on ? g_keyboard_backlight : 0);
  if (logger != NULL) {
    Y_LOG(
        logger, &kRuntimeLogModule, Y_LOG_LEVEL_INFO,
        is_on ? "display_on" : "display_off");
  }
}

bool DisplayPowerIsOn(void) { return g_is_display_on; }

uint16_t DisplayPowerGetTimeout(void) { return g_display_timeout_s; }

uint8_t DisplayPowerGetDisplayBacklight(void) { return g_display_backlight; }

uint8_t DisplayPowerGetKeyboardBacklight(void) { return g_keyboard_backlight; }

void DisplayPowerSetTimeout(uint16_t seconds) {
  g_display_timeout_s = seconds;
  g_last_key_us = esp_timer_get_time();
}

void DisplayPowerSetDisplayBacklight(uint8_t level) {
  g_display_backlight = level;
  DisplaySetBacklight(level);
}

void DisplayPowerSetKeyboardBacklight(uint8_t level) {
  g_keyboard_backlight = level;
  if (g_is_display_on) {
    KeyboardSetBacklight(level);
  }
}

bool DisplayPowerConsumeWakeKey(KeyboardEvent event, YLogger* logger) {
  const uint64_t bit = 1ull << event.key;
  if (event.is_pressed) {
    g_last_key_us = esp_timer_get_time();
    if (!g_is_display_on) {
      g_waking_keys |= bit;
      DisplayPowerSetOn(true, logger);
      return true;
    }
  } else if (g_waking_keys & bit) {
    g_waking_keys &= ~bit;
    return true;
  }
  return false;
}

void DisplayPowerTick(bool can_blank, YLogger* logger) {
  if (!can_blank) {
    g_last_key_us = esp_timer_get_time();
    return;
  }
  if (g_is_display_on && g_display_timeout_s > 0 &&
      esp_timer_get_time() - g_last_key_us >
          (int64_t)g_display_timeout_s * 1000000) {
    DisplayPowerSetOn(false, logger);
  }
}
