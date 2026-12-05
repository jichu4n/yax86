#include "settings.h"

#include <stdio.h>
#include <string.h>

#include "console.h"
#include "core/util.h"
#include "sdcard.h"
#include "shared/config/config_file_fatfs.h"
#include "shared/fs/fs_fatfs.h"

static const char kSettingsPath[] = "yax86/yax86.cfg";
static const char kBootDefaultKey[] = "boot_default";
static const char kFontKey[] = "font";
static const char kDisplayTimeoutKey[] = "display_timeout";
static const char kDisplayBrightnessKey[] = "display_brightness";
static const char kKeyboardBrightnessKey[] = "keyboard_brightness";

// Map yax86.cfg's 1..255 display_brightness onto the T-Deck's 1..16 backlight
// steps: 1..16 -> 1, 17..32 -> 2, ..., 241..255 -> 16.
static uint8_t MapDisplayBrightness(uint8_t brightness) {
  const uint8_t level = (uint8_t)((brightness + 15) / 16);
  if (level < 1) {
    return 1;
  }
  return level > kLcdMaxBacklight ? kLcdMaxBacklight : level;
}

static bool TakeSettingsPair(
    const char* key, const char* value, void* context,
    char problem[kConfigFileProblemLength + 1]) {
  Settings* settings = context;
  if (strcmp(key, kBootDefaultKey) == 0) {
    VMEntry entry;
    settings->boot_default[0] = '\0';
    if (value[0] != '\0' && !VMEntryMake(value, &entry)) {
      snprintf(
          problem, kConfigFileProblemLength + 1,
          "boot_default is not a VM's name");
      return false;
    }
    snprintf(
        settings->boot_default, sizeof(settings->boot_default), "%s", value);
    return true;
  }
  if (strcmp(key, kFontKey) == 0) {
    if (!Font4x9FromName(value, &settings->font)) {
      STARTUP_WARN(
          "settings_value_ignored", Y_LOG_STRING("key", kFontKey),
          Y_LOG_STRING("value", value));
    }
    return true;
  }
  if (strcmp(key, kDisplayTimeoutKey) == 0) {
    uint64_t seconds = 0;
    if (!YLogfmtParseUInt(value, &seconds) ||
        seconds > kSettingsMaxDisplayTimeout) {
      snprintf(
          problem, kConfigFileProblemLength + 1,
          "display_timeout is not 0 to %u",
          (unsigned)kSettingsMaxDisplayTimeout);
      return false;
    }
    settings->display_timeout = (uint16_t)seconds;
    return true;
  }
  if (strcmp(key, kDisplayBrightnessKey) == 0) {
    uint64_t brightness = 0;
    if (!YLogfmtParseUInt(value, &brightness) ||
        brightness < kSettingsMinDisplayBrightness ||
        brightness > kSettingsMaxBrightness) {
      snprintf(
          problem, kConfigFileProblemLength + 1,
          "display_brightness is not %u to %u",
          (unsigned)kSettingsMinDisplayBrightness,
          (unsigned)kSettingsMaxBrightness);
      return false;
    }
    settings->display_backlight = MapDisplayBrightness((uint8_t)brightness);
    settings->has_display_backlight = true;
    return true;
  }
  if (strcmp(key, kKeyboardBrightnessKey) == 0) {
    uint64_t brightness = 0;
    if (!YLogfmtParseUInt(value, &brightness) ||
        brightness > kSettingsMaxBrightness) {
      snprintf(
          problem, kConfigFileProblemLength + 1,
          "keyboard_brightness is not 0 to %u",
          (unsigned)kSettingsMaxBrightness);
      return false;
    }
    settings->keyboard_backlight = (uint8_t)brightness;
    settings->has_keyboard_backlight = true;
    return true;
  }
  // Ignore keys meant for other boards or later firmware.
  STARTUP_WARN("settings_key_ignored", Y_LOG_STRING("key", key));
  return true;
}

bool SettingsRead(
    Settings* settings, char problem[kConfigFileProblemLength + 1]) {
  settings->boot_default[0] = '\0';
  settings->font = kFont4x9Default;
  settings->display_timeout = kSettingsDefaultDisplayTimeout;
  settings->display_backlight = kSettingsDefaultDisplayBacklight;
  settings->keyboard_backlight = kSettingsDefaultKeyboardBacklight;
  settings->has_display_backlight = false;
  settings->has_keyboard_backlight = false;
  problem[0] = '\0';

  if (!SdcardGetInfo().is_fatfs_mounted) {
    return true;
  }
  const ConfigFileResult result =
      ConfigFileFatFsRead(kSettingsPath, TakeSettingsPair, settings, problem);
  if (result == kConfigFileMissing) {
    problem[0] = '\0';
    return true;
  }
  if (result == kConfigFileProblem) {
    STARTUP_WARN("settings_problem", Y_LOG_STRING("problem", problem));
    return false;
  }
  VMEntry entry;
  if (settings->boot_default[0] != '\0' &&
      (!VMEntryMake(settings->boot_default, &entry) || !FSExists(entry.path))) {
    snprintf(
        problem, kConfigFileProblemLength + 1, "no VM named %s",
        settings->boot_default);
    settings->boot_default[0] = '\0';
    STARTUP_WARN("settings_problem", Y_LOG_STRING("problem", problem));
    return false;
  }
  return true;
}
