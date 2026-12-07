#include "settings.h"

#include <stdio.h>
#include <string.h>

#include "console.h"
#include "core/util.h"
#include "ff.h"
#include "sdcard.h"
#include "shared/config/config_file_fatfs.h"
#include "shared/fs/fs_fatfs.h"

static const char kSettingsDir[] = "yax86";
static const char kSettingsPath[] = "yax86/yax86.cfg";
static const char kBootDefaultKey[] = "boot_default";
static const char kBootDelayKey[] = "boot_delay";
static const char kBootDelayNeverValue[] = "never";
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

// Inverse mapping from 1..16 backlight steps to 15..255, which round-trips
// through MapDisplayBrightness() for every step.
static uint8_t UnmapDisplayBacklight(uint8_t level) {
  if (level < 1) {
    level = 1;
  } else if (level > kLcdMaxBacklight) {
    level = kLcdMaxBacklight;
  }
  return (uint8_t)(level * 16 - 1);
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
  if (strcmp(key, kBootDelayKey) == 0) {
    if (strcmp(value, kBootDelayNeverValue) == 0) {
      settings->boot_delay = kSettingsBootDelayNever;
      return true;
    }
    uint64_t seconds = 0;
    if (!YLogfmtParseUInt(value, &seconds) || seconds > kSettingsMaxBootDelay) {
      snprintf(
          problem, kConfigFileProblemLength + 1,
          "boot_delay is not 0 to %u or never",
          (unsigned)kSettingsMaxBootDelay);
      return false;
    }
    settings->boot_delay = (uint8_t)seconds;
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
  settings->boot_delay = kSettingsDefaultBootDelay;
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

static bool SaveSetting(
    const char* key, const char* value,
    char problem[kConfigFileProblemLength + 1]) {
  const SdcardInfo sd = SdcardGetInfo();
  if (sd.state == kSdcardNoCard) {
    snprintf(problem, kConfigFileProblemLength + 1, "no SD card");
    return false;
  }
  if (!sd.is_fatfs_mounted) {
    snprintf(problem, kConfigFileProblemLength + 1, "no FAT filesystem");
    return false;
  }
  const FRESULT dir = f_mkdir(kSettingsDir);
  if (dir != FR_OK && dir != FR_EXIST) {
    snprintf(problem, kConfigFileProblemLength + 1, "could not create yax86");
    return false;
  }
  const ConfigFileSetting setting = {.key = key, .value = value};
  return ConfigFileFatFsUpdate(kSettingsPath, &setting, 1, problem);
}

bool SettingsSaveBootDefault(
    Settings* settings, const char* name,
    char problem[kConfigFileProblemLength + 1]) {
  if (!SaveSetting(kBootDefaultKey, name, problem)) {
    return false;
  }
  snprintf(settings->boot_default, sizeof(settings->boot_default), "%s", name);
  return true;
}

bool SettingsSaveBootDelay(
    Settings* settings, uint8_t boot_delay,
    char problem[kConfigFileProblemLength + 1]) {
  settings->boot_delay = boot_delay;
  char number[4];
  const char* value = kBootDelayNeverValue;
  if (boot_delay != kSettingsBootDelayNever) {
    snprintf(number, sizeof(number), "%u", (unsigned)boot_delay);
    value = number;
  }
  return SaveSetting(kBootDelayKey, value, problem);
}

bool SettingsSaveFont(
    Settings* settings, Font4x9 font,
    char problem[kConfigFileProblemLength + 1]) {
  settings->font = font;
  return SaveSetting(kFontKey, Font4x9Name(font), problem);
}

bool SettingsSaveDisplayTimeout(
    Settings* settings, uint16_t seconds,
    char problem[kConfigFileProblemLength + 1]) {
  settings->display_timeout = seconds;
  char value[8];
  snprintf(value, sizeof(value), "%u", (unsigned)seconds);
  return SaveSetting(kDisplayTimeoutKey, value, problem);
}

bool SettingsSaveDisplayBacklight(
    Settings* settings, uint8_t level,
    char problem[kConfigFileProblemLength + 1]) {
  settings->display_backlight = level;
  settings->has_display_backlight = true;
  char value[4];
  snprintf(value, sizeof(value), "%u", (unsigned)UnmapDisplayBacklight(level));
  return SaveSetting(kDisplayBrightnessKey, value, problem);
}

bool SettingsSaveKeyboardBacklight(
    Settings* settings, uint8_t level,
    char problem[kConfigFileProblemLength + 1]) {
  settings->keyboard_backlight = level;
  settings->has_keyboard_backlight = true;
  char value[4];
  snprintf(value, sizeof(value), "%u", (unsigned)level);
  return SaveSetting(kKeyboardBrightnessKey, value, problem);
}
