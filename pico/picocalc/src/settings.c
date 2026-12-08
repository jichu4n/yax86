#include "settings.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "core/platform.h"
#include "hardware/clocks.h"
#include "pico/platform.h"
#include "runtime_log.h"
#include "shared/fs/fs_fatfs.h"

static const char kSettingsPath[] = "yax86/yax86.cfg";
static const char kBootDefaultKey[] = "boot_default";
static const char kBootDelayKey[] = "boot_delay";
static const char kBootDelayNeverValue[] = "never";
static const char kFontKey[] = "font";
static const char kDisplayTimeoutKey[] = "display_timeout";
static const char kDisplayBrightnessKey[] = "display_brightness";
static const char kKeyboardBrightnessKey[] = "keyboard_brightness";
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
  if (strcasecmp(key, kSystemClockKey) == 0) {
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
  char problem[kConfigFileProblemLength + 1];
  ConfigFileRead(kSettingsPath, TakeSystemClockOnly, &clock, problem);
  return clock;
}

static bool TakeSettingsPair(
    const char* key, const char* value, void* context,
    char problem[kConfigFileProblemLength + 1]) {
  Settings* settings = context;
  // Every pair as the file has it, before it is checked, so that the log
  // shows what the settings were read from.
  SYSTEM_INFO(
      "settings_key", Y_LOG_STRING("key", key), Y_LOG_STRING("value", value));
  if (strcasecmp(key, kBootDefaultKey) == 0) {
    VMEntry entry;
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
  if (strcasecmp(key, kBootDelayKey) == 0) {
    if (strcasecmp(value, kBootDelayNeverValue) == 0) {
      settings->boot_delay = kSettingsBootDelayNever;
      return true;
    }
    uint64_t seconds = 0;
    if (!YLogfmtParseUInt(value, &seconds) || seconds > kSettingsMaxBootDelay) {
      snprintf(
          problem, kConfigFileProblemLength + 1,
          "boot_delay is not 0 to %u or %s", (unsigned)kSettingsMaxBootDelay,
          kBootDelayNeverValue);
      return false;
    }
    settings->boot_delay = (uint8_t)seconds;
    return true;
  }
  if (strcasecmp(key, kFontKey) == 0) {
    if (!Font4x10FromName(value, &settings->font)) {
      SYSTEM_WARN(
          "settings_value_ignored", Y_LOG_STRING("key", kFontKey),
          Y_LOG_STRING("value", value));
    }
    return true;
  }
  if (strcasecmp(key, kDisplayTimeoutKey) == 0) {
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
  if (strcasecmp(key, kDisplayBrightnessKey) == 0) {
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
    settings->display_brightness = (uint8_t)brightness;
    settings->has_display_brightness = true;
    return true;
  }
  if (strcasecmp(key, kKeyboardBrightnessKey) == 0) {
    uint64_t brightness = 0;
    if (!YLogfmtParseUInt(value, &brightness) ||
        brightness > kSettingsMaxBrightness) {
      snprintf(
          problem, kConfigFileProblemLength + 1,
          "keyboard_brightness is not 0 to %u",
          (unsigned)kSettingsMaxBrightness);
      return false;
    }
    settings->keyboard_brightness = (uint8_t)brightness;
    settings->has_keyboard_brightness = true;
    return true;
  }
  if (strcasecmp(key, kSystemClockKey) == 0) {
    if (!SettingsSystemClockFromName(value, &settings->system_clock)) {
      SYSTEM_WARN(
          "settings_value_ignored", Y_LOG_STRING("key", kSystemClockKey),
          Y_LOG_STRING("value", value));
    }
    return true;
  }
  // A key this firmware does not know, perhaps one a later firmware wrote,
  // is left for whatever reads it, rather than stopping the reading.
  SYSTEM_WARN("settings_key_ignored", Y_LOG_STRING("key", key));
  return true;
}

// SettingsRead(), but for logging its problem.
static bool ReadFile(
    Settings* settings, char problem[kConfigFileProblemLength + 1]) {
  settings->boot_default[0] = '\0';
  settings->boot_delay = kSettingsDefaultBootDelay;
  settings->font = kFont4x10Default;
  settings->display_timeout = kSettingsDefaultDisplayTimeout;
  settings->display_brightness = kSettingsDefaultDisplayBrightness;
  settings->keyboard_brightness = kSettingsDefaultKeyboardBrightness;
  settings->has_display_brightness = false;
  settings->has_keyboard_brightness = false;
  settings->system_clock = kSystemClockDefault;
  const ConfigFileResult result =
      ConfigFileRead(kSettingsPath, TakeSettingsPair, settings, problem);
  bool ok = result != kConfigFileProblem;
  if (result == kConfigFileMissing) {
    problem[0] = '\0';
  }
  VMEntry entry;
  if (settings->boot_default[0] != '\0' &&
      (!VMEntryMake(settings->boot_default, &entry) || !FSExists(entry.path))) {
    if (ok) {
      snprintf(
          problem, kConfigFileProblemLength + 1, "no VM named %s",
          settings->boot_default);
      ok = false;
    }
    settings->boot_default[0] = '\0';
  }
  return ok;
}

bool SettingsRead(
    Settings* settings, char problem[kConfigFileProblemLength + 1]) {
  if (ReadFile(settings, problem)) {
    return true;
  }
  SYSTEM_WARN("settings_problem", Y_LOG_STRING("problem", problem));
  return false;
}

bool SettingsSaveBootDefault(
    Settings* settings, const char* name,
    char problem[kConfigFileProblemLength + 1]) {
  const ConfigFileSetting setting = {.key = kBootDefaultKey, .value = name};
  if (!ConfigFileUpdate(kSettingsPath, &setting, 1, problem)) {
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
  const ConfigFileSetting setting = {.key = kBootDelayKey, .value = value};
  return ConfigFileUpdate(kSettingsPath, &setting, 1, problem);
}

bool SettingsSaveFont(
    Settings* settings, Font4x10 font,
    char problem[kConfigFileProblemLength + 1]) {
  settings->font = font;
  const ConfigFileSetting setting = {
      .key = kFontKey, .value = Font4x10Name(font)};
  return ConfigFileUpdate(kSettingsPath, &setting, 1, problem);
}

bool SettingsSaveDisplayTimeout(
    Settings* settings, uint16_t seconds,
    char problem[kConfigFileProblemLength + 1]) {
  settings->display_timeout = seconds;
  char value[8];
  snprintf(value, sizeof(value), "%u", (unsigned)seconds);
  const ConfigFileSetting setting = {.key = kDisplayTimeoutKey, .value = value};
  return ConfigFileUpdate(kSettingsPath, &setting, 1, problem);
}

bool SettingsSaveBrightness(
    Settings* settings, uint8_t display_brightness, uint8_t keyboard_brightness,
    char problem[kConfigFileProblemLength + 1]) {
  settings->display_brightness = display_brightness;
  settings->keyboard_brightness = keyboard_brightness;
  settings->has_display_brightness = true;
  settings->has_keyboard_brightness = true;
  char display_value[4];
  char keyboard_value[4];
  snprintf(
      display_value, sizeof(display_value), "%u", (unsigned)display_brightness);
  snprintf(
      keyboard_value, sizeof(keyboard_value), "%u",
      (unsigned)keyboard_brightness);
  const ConfigFileSetting pairs[2] = {
      {.key = kDisplayBrightnessKey, .value = display_value},
      {.key = kKeyboardBrightnessKey, .value = keyboard_value},
  };
  return ConfigFileUpdate(
      kSettingsPath, pairs, sizeof(pairs) / sizeof(pairs[0]), problem);
}

bool SettingsSaveSystemClock(
    Settings* settings, SystemClock clock,
    char problem[kConfigFileProblemLength + 1]) {
  const ConfigFileSetting setting = {
      .key = kSystemClockKey, .value = SettingsSystemClockName(clock)};
  if (!ConfigFileUpdate(kSettingsPath, &setting, 1, problem)) {
    return false;
  }
  if (settings != NULL) {
    settings->system_clock = clock;
  }
  return true;
}
