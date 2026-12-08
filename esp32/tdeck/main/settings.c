#include "settings.h"

#include <stdio.h>
#include <string.h>

#include "console.h"
#include "core/util.h"
#include "sdcard.h"
#include "shared/settings/settings_fatfs.h"

static const char kVolumeKey[] = "volume";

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

static bool TakeSettingsFont(const char* value, void* context) {
  Settings* settings = context;
  return Font4x9FromName(value, &settings->font);
}

static CardSettingsKeyResult TakeSettingsExtra(
    const char* key, const char* value, void* context) {
  Settings* settings = context;
  if (strcmp(key, kVolumeKey) == 0) {
    uint64_t volume = 0;
    if (!YLogfmtParseUInt(value, &volume) || volume > kSpeakerMaxVolume) {
      return kCardSettingsKeyIgnoredValue;
    }
    settings->volume = (uint8_t)volume;
    return kCardSettingsKeyHandled;
  }
  return kCardSettingsKeyUnknown;
}

static void OnSettingsIgnored(
    const char* key, const char* value, void* context) {
  (void)context;
  if (value != NULL) {
    STARTUP_WARN(
        "settings_value_ignored", Y_LOG_STRING("key", key),
        Y_LOG_STRING("value", value));
  } else {
    STARTUP_WARN("settings_key_ignored", Y_LOG_STRING("key", key));
  }
}

static void ApplyCardSettings(Settings* settings, const CardSettings* card) {
  snprintf(
      settings->boot_default, sizeof(settings->boot_default), "%s",
      card->boot_default);
  settings->boot_delay = card->boot_delay;
  settings->display_timeout = card->display_timeout;
  settings->display_backlight =
      card->has_display_brightness
          ? MapDisplayBrightness(card->display_brightness)
          : kSettingsDefaultDisplayBacklight;
  settings->keyboard_backlight = card->has_keyboard_brightness
                                     ? card->keyboard_brightness
                                     : kSettingsDefaultKeyboardBacklight;
  settings->has_display_backlight = card->has_display_brightness;
  settings->has_keyboard_backlight = card->has_keyboard_brightness;
}

bool SettingsRead(
    Settings* settings, char problem[kConfigFileProblemLength + 1]) {
  CardSettings card;
  CardSettingsInit(&card);
  ApplyCardSettings(settings, &card);
  settings->font = kFont4x9Default;
  settings->volume = kSettingsDefaultVolume;
  problem[0] = '\0';

  if (!SdcardGetInfo().is_fatfs_mounted) {
    return true;
  }
  const CardSettingsHooks hooks = {
      .on_pair = NULL,
      .take_font = TakeSettingsFont,
      .take_extra = TakeSettingsExtra,
      .on_ignored = OnSettingsIgnored,
      .context = settings,
  };
  const bool ok = CardSettingsFatFsRead(&card, &hooks, problem);
  ApplyCardSettings(settings, &card);
  if (!ok) {
    STARTUP_WARN("settings_problem", Y_LOG_STRING("problem", problem));
  }
  return ok;
}

static bool CheckWritableCard(char problem[kConfigFileProblemLength + 1]) {
  problem[0] = '\0';
  const SdcardInfo sd = SdcardGetInfo();
  if (sd.state == kSdcardNoCard) {
    snprintf(problem, kConfigFileProblemLength + 1, "no SD card");
    return false;
  }
  if (!sd.is_fatfs_mounted) {
    snprintf(problem, kConfigFileProblemLength + 1, "no FAT filesystem");
    return false;
  }
  return true;
}

bool SettingsSaveBootDefault(
    Settings* settings, const char* name,
    char problem[kConfigFileProblemLength + 1]) {
  if (!CheckWritableCard(problem) ||
      !CardSettingsFatFsSaveBootDefault(name, problem)) {
    return false;
  }
  snprintf(settings->boot_default, sizeof(settings->boot_default), "%s", name);
  return true;
}

bool SettingsSaveBootDelay(
    Settings* settings, uint8_t boot_delay,
    char problem[kConfigFileProblemLength + 1]) {
  settings->boot_delay = boot_delay;
  return CheckWritableCard(problem) &&
         CardSettingsFatFsSaveBootDelay(boot_delay, problem);
}

bool SettingsSaveFont(
    Settings* settings, Font4x9 font,
    char problem[kConfigFileProblemLength + 1]) {
  settings->font = font;
  return CheckWritableCard(problem) &&
         CardSettingsFatFsSaveFont(Font4x9Name(font), problem);
}

bool SettingsSaveDisplayTimeout(
    Settings* settings, uint16_t seconds,
    char problem[kConfigFileProblemLength + 1]) {
  settings->display_timeout = seconds;
  return CheckWritableCard(problem) &&
         CardSettingsFatFsSaveDisplayTimeout(seconds, problem);
}

bool SettingsSaveDisplayBacklight(
    Settings* settings, uint8_t level,
    char problem[kConfigFileProblemLength + 1]) {
  settings->display_backlight = level;
  settings->has_display_backlight = true;
  return CheckWritableCard(problem) &&
         CardSettingsFatFsSaveDisplayBrightness(
             UnmapDisplayBacklight(level), problem);
}

bool SettingsSaveVolume(
    Settings* settings, uint8_t volume,
    char problem[kConfigFileProblemLength + 1]) {
  if (volume > kSpeakerMaxVolume) {
    volume = kSpeakerMaxVolume;
  }
  settings->volume = volume;
  char value[4];
  snprintf(value, sizeof(value), "%u", (unsigned)volume);
  const ConfigFileSetting setting = {.key = kVolumeKey, .value = value};
  return CheckWritableCard(problem) &&
         CardSettingsFatFsUpdate(&setting, 1, problem);
}

bool SettingsSaveKeyboardBacklight(
    Settings* settings, uint8_t level,
    char problem[kConfigFileProblemLength + 1]) {
  settings->keyboard_backlight = level;
  settings->has_keyboard_backlight = true;
  return CheckWritableCard(problem) &&
         CardSettingsFatFsSaveKeyboardBrightness(level, problem);
}
