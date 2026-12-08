#include "settings.h"

#include <stdio.h>
#include <string.h>

#include "disk_image.h"
#include "hardware/clocks.h"
#include "pico/platform.h"
#include "runtime_log.h"
#include "shared/config/config_file_fatfs.h"
#include "shared/settings/settings_fatfs.h"

static const char kSystemClockKey[] = "system_clock_mhz";

typedef struct SystemClockInfo {
  uint32_t khz;
  const char* name;
  const char* label;
} SystemClockInfo;

static const SystemClockInfo kSystemClocks[kNumSystemClocks] = {
    [kSystemClock250MHz] = {250000, "250", "250MHz"},
    [kSystemClock300MHz] = {300000, "300", "300MHz"},
    [kSystemClock360MHz] = {360000, "360", "360MHz"},
};

uint32_t SettingsSystemClockKHz(SystemClock clock) {
  return clock < kNumSystemClocks ? kSystemClocks[clock].khz
                                  : kSystemClocks[kSystemClockDefault].khz;
}

uint16_t SettingsSystemClockMHz(SystemClock clock) {
  return (uint16_t)(SettingsSystemClockKHz(clock) / (MHZ / KHZ));
}

const char* SettingsSystemClockName(SystemClock clock) {
  return clock < kNumSystemClocks ? kSystemClocks[clock].name
                                  : kSystemClocks[kSystemClockDefault].name;
}

const char* SettingsSystemClockLabel(SystemClock clock) {
  return clock < kNumSystemClocks ? kSystemClocks[clock].label
                                  : kSystemClocks[kSystemClockDefault].label;
}

bool SettingsSystemClockFromName(const char* name, SystemClock* clock) {
  for (uint8_t i = 0; i < kNumSystemClocks; ++i) {
    if (strcmp(name, kSystemClocks[i].name) == 0) {
      *clock = (SystemClock)i;
      return true;
    }
  }
  return false;
}

static bool TakeSystemClockOnly(
    const char* key, const char* value, void* context,
    char problem[kConfigFileProblemLength + 1]) {
  (void)problem;
  if (strcmp(key, kSystemClockKey) == 0) {
    SystemClock parsed = kSystemClockDefault;
    if (SettingsSystemClockFromName(value, &parsed)) {
      *(SystemClock*)context = parsed;
    }
  }
  return true;
}

// Kept out of line so its problem buffer is off core 0's stack before
// DisplayStart() runs.
__noinline SystemClock SettingsReadSystemClock(void) {
  SystemClock clock = kSystemClockDefault;
  if (DiskImageMountCard() != kDiskImageOpen) {
    return clock;
  }
  char problem[kConfigFileProblemLength + 1];
  ConfigFileFatFsRead(kSettingsPath, TakeSystemClockOnly, &clock, problem);
  return clock;
}

static void OnSettingsPair(const char* key, const char* value, void* context) {
  (void)context;
  // Every pair as the file has it, before it is checked, so that the log
  // shows what the settings were read from.
  SYSTEM_INFO(
      "settings_key", Y_LOG_STRING("key", key), Y_LOG_STRING("value", value));
}

static bool TakeSettingsFont(const char* value, void* context) {
  Settings* settings = context;
  return Font4x10FromName(value, &settings->font);
}

static CardSettingsKeyResult TakeSettingsExtra(
    const char* key, const char* value, void* context,
    char problem[kConfigFileProblemLength + 1]) {
  (void)problem;
  Settings* settings = context;
  if (strcmp(key, kSystemClockKey) == 0) {
    return SettingsSystemClockFromName(value, &settings->system_clock)
               ? kCardSettingsKeyHandled
               : kCardSettingsKeyIgnoredValue;
  }
  return kCardSettingsKeyUnknown;
}

static void OnSettingsIgnored(
    const char* key, const char* value, void* context) {
  (void)context;
  if (value != NULL) {
    SYSTEM_WARN(
        "settings_value_ignored", Y_LOG_STRING("key", key),
        Y_LOG_STRING("value", value));
  } else {
    SYSTEM_WARN("settings_key_ignored", Y_LOG_STRING("key", key));
  }
}

static void ApplyCardSettings(Settings* settings, const CardSettings* card) {
  snprintf(
      settings->boot_default, sizeof(settings->boot_default), "%s",
      card->boot_default);
  settings->boot_delay = card->boot_delay;
  settings->display_timeout = card->display_timeout;
  settings->display_brightness = card->display_brightness;
  settings->keyboard_brightness = card->keyboard_brightness;
  settings->has_display_brightness = card->has_display_brightness;
  settings->has_keyboard_brightness = card->has_keyboard_brightness;
}

bool SettingsRead(
    Settings* settings, char problem[kConfigFileProblemLength + 1]) {
  CardSettings card;
  CardSettingsInit(&card);
  ApplyCardSettings(settings, &card);
  settings->font = kFont4x10Default;
  settings->system_clock = kSystemClockDefault;
  problem[0] = '\0';

  if (DiskImageMountCard() != kDiskImageOpen) {
    return true;
  }
  const CardSettingsHooks hooks = {
      .on_pair = OnSettingsPair,
      .take_font = TakeSettingsFont,
      .take_extra = TakeSettingsExtra,
      .on_ignored = OnSettingsIgnored,
      .context = settings,
  };
  const bool ok = CardSettingsFatFsRead(&card, &hooks, problem);
  ApplyCardSettings(settings, &card);
  if (!ok) {
    SYSTEM_WARN("settings_problem", Y_LOG_STRING("problem", problem));
  }
  return ok;
}

static bool MountForWrite(char problem[kConfigFileProblemLength + 1]) {
  problem[0] = '\0';
  if (DiskImageMountCard() != kDiskImageOpen) {
    snprintf(problem, kConfigFileProblemLength + 1, "no SD card to write");
    return false;
  }
  return true;
}

bool SettingsSaveBootDefault(
    Settings* settings, const char* name,
    char problem[kConfigFileProblemLength + 1]) {
  if (!MountForWrite(problem) ||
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
  return MountForWrite(problem) &&
         CardSettingsFatFsSaveBootDelay(boot_delay, problem);
}

bool SettingsSaveFont(
    Settings* settings, Font4x10 font,
    char problem[kConfigFileProblemLength + 1]) {
  settings->font = font;
  return MountForWrite(problem) &&
         CardSettingsFatFsSaveFont(Font4x10Name(font), problem);
}

bool SettingsSaveDisplayTimeout(
    Settings* settings, uint16_t seconds,
    char problem[kConfigFileProblemLength + 1]) {
  settings->display_timeout = seconds;
  return MountForWrite(problem) &&
         CardSettingsFatFsSaveDisplayTimeout(seconds, problem);
}

bool SettingsSaveBrightness(
    Settings* settings, uint8_t display_brightness, uint8_t keyboard_brightness,
    char problem[kConfigFileProblemLength + 1]) {
  settings->display_brightness = display_brightness;
  settings->keyboard_brightness = keyboard_brightness;
  settings->has_display_brightness = true;
  settings->has_keyboard_brightness = true;
  return MountForWrite(problem) &&
         CardSettingsFatFsSaveBrightness(
             display_brightness, keyboard_brightness, problem);
}

bool SettingsSaveSystemClock(
    Settings* settings, SystemClock clock,
    char problem[kConfigFileProblemLength + 1]) {
  const ConfigFileSetting setting = {
      .key = kSystemClockKey, .value = SettingsSystemClockName(clock)};
  if (!MountForWrite(problem) ||
      !CardSettingsFatFsUpdate(&setting, 1, problem)) {
    return false;
  }
  if (settings != NULL) {
    settings->system_clock = clock;
  }
  return true;
}
