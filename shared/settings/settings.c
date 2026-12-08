#include "shared/settings/settings.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "core/util.h"
#include "ff.h"
#include "shared/fs/fs.h"

enum {
  // Buffer sizes (including NUL) for formatted numeric setting values.
  kBootDelayValueSize = 6,
  kDisplayTimeoutValueSize = 8,
  kBrightnessValueSize = 4,
};

// Parser state passed as context to TakePair().
typedef struct CardSettingsParser {
  CardSettings* settings;
  CardSettingsHooks hooks;
} CardSettingsParser;

const char kCardSettingsDir[] = "yax86";
const char kCardSettingsPath[] = "yax86/yax86.cfg";

static const char kBootDefaultKey[] = "boot_default";
static const char kBootDelayKey[] = "boot_delay";
static const char kBootDelayNeverValue[] = "never";
static const char kFontKey[] = "font";
static const char kDisplayTimeoutKey[] = "display_timeout";
static const char kDisplayBrightnessKey[] = "display_brightness";
static const char kKeyboardBrightnessKey[] = "keyboard_brightness";

void CardSettingsInit(CardSettings* settings) {
  settings->boot_default[0] = '\0';
  settings->boot_delay = kCardSettingsDefaultBootDelay;
  settings->display_timeout = kCardSettingsDefaultDisplayTimeout;
  settings->display_brightness = kCardSettingsDefaultDisplayBrightness;
  settings->keyboard_brightness = kCardSettingsDefaultKeyboardBrightness;
  settings->has_display_brightness = false;
  settings->has_keyboard_brightness = false;
}

static void CardSettingsParserInit(
    CardSettingsParser* parser, CardSettings* settings,
    const CardSettingsHooks* hooks) {
  static const CardSettingsHooks kEmptyHooks = {0};
  CardSettingsInit(settings);
  parser->settings = settings;
  parser->hooks = hooks != NULL ? *hooks : kEmptyHooks;
}

static bool CardSettingsTakePair(
    const char* key, const char* value, void* context,
    char problem[kConfigFileProblemLength + 1]) {
  CardSettingsParser* parser = context;
  CardSettings* settings = parser->settings;
  if (parser->hooks.on_pair != NULL) {
    parser->hooks.on_pair(key, value, parser->hooks.context);
  }
  if (strcmp(key, kBootDefaultKey) == 0) {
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
  if (strcmp(key, kBootDelayKey) == 0) {
    if (strcasecmp(value, kBootDelayNeverValue) == 0) {
      settings->boot_delay = kCardSettingsBootDelayNever;
      return true;
    }
    uint64_t seconds = 0;
    if (!YLogfmtParseUInt(value, &seconds) ||
        seconds > kCardSettingsMaxBootDelay) {
      snprintf(
          problem, kConfigFileProblemLength + 1,
          "boot_delay is not 0 to %u or %s",
          (unsigned)kCardSettingsMaxBootDelay, kBootDelayNeverValue);
      return false;
    }
    settings->boot_delay = (uint8_t)seconds;
    return true;
  }
  if (strcmp(key, kFontKey) == 0) {
    if (parser->hooks.take_font == NULL ||
        !parser->hooks.take_font(value, parser->hooks.context)) {
      if (parser->hooks.on_ignored != NULL) {
        parser->hooks.on_ignored(kFontKey, value, parser->hooks.context);
      }
    }
    return true;
  }
  if (strcmp(key, kDisplayTimeoutKey) == 0) {
    uint64_t seconds = 0;
    if (!YLogfmtParseUInt(value, &seconds) ||
        seconds > kCardSettingsMaxDisplayTimeout) {
      snprintf(
          problem, kConfigFileProblemLength + 1,
          "display_timeout is not 0 to %u",
          (unsigned)kCardSettingsMaxDisplayTimeout);
      return false;
    }
    settings->display_timeout = (uint16_t)seconds;
    return true;
  }
  if (strcmp(key, kDisplayBrightnessKey) == 0) {
    uint64_t brightness = 0;
    if (!YLogfmtParseUInt(value, &brightness) ||
        brightness < kCardSettingsMinDisplayBrightness ||
        brightness > kCardSettingsMaxBrightness) {
      snprintf(
          problem, kConfigFileProblemLength + 1,
          "display_brightness is not %u to %u",
          (unsigned)kCardSettingsMinDisplayBrightness,
          (unsigned)kCardSettingsMaxBrightness);
      return false;
    }
    settings->display_brightness = (uint8_t)brightness;
    settings->has_display_brightness = true;
    return true;
  }
  if (strcmp(key, kKeyboardBrightnessKey) == 0) {
    uint64_t brightness = 0;
    if (!YLogfmtParseUInt(value, &brightness) ||
        brightness > kCardSettingsMaxBrightness) {
      snprintf(
          problem, kConfigFileProblemLength + 1,
          "keyboard_brightness is not 0 to %u",
          (unsigned)kCardSettingsMaxBrightness);
      return false;
    }
    settings->keyboard_brightness = (uint8_t)brightness;
    settings->has_keyboard_brightness = true;
    return true;
  }
  if (parser->hooks.take_extra != NULL) {
    const CardSettingsKeyResult extra =
        parser->hooks.take_extra(key, value, parser->hooks.context);
    if (extra == kCardSettingsKeyHandled) {
      return true;
    }
    if (extra == kCardSettingsKeyIgnoredValue) {
      if (parser->hooks.on_ignored != NULL) {
        parser->hooks.on_ignored(key, value, parser->hooks.context);
      }
      return true;
    }
  }
  // Ignore keys meant for other boards or later firmware.
  if (parser->hooks.on_ignored != NULL) {
    parser->hooks.on_ignored(key, NULL, parser->hooks.context);
  }
  return true;
}

static void CardSettingsFormatBootDefault(
    const char* name, ConfigFileSetting* setting) {
  setting->key = kBootDefaultKey;
  setting->value = name;
}

static void CardSettingsFormatBootDelay(
    uint8_t boot_delay, char value[kBootDelayValueSize],
    ConfigFileSetting* setting) {
  if (boot_delay == kCardSettingsBootDelayNever) {
    snprintf(value, kBootDelayValueSize, "%s", kBootDelayNeverValue);
  } else {
    snprintf(value, kBootDelayValueSize, "%u", (unsigned)boot_delay);
  }
  setting->key = kBootDelayKey;
  setting->value = value;
}

static void CardSettingsFormatFont(
    const char* font_name, ConfigFileSetting* setting) {
  setting->key = kFontKey;
  setting->value = font_name;
}

static void CardSettingsFormatDisplayTimeout(
    uint16_t seconds, char value[kDisplayTimeoutValueSize],
    ConfigFileSetting* setting) {
  snprintf(value, kDisplayTimeoutValueSize, "%u", (unsigned)seconds);
  setting->key = kDisplayTimeoutKey;
  setting->value = value;
}

static void CardSettingsFormatDisplayBrightness(
    uint8_t brightness, char value[kBrightnessValueSize],
    ConfigFileSetting* setting) {
  snprintf(value, kBrightnessValueSize, "%u", (unsigned)brightness);
  setting->key = kDisplayBrightnessKey;
  setting->value = value;
}

static void CardSettingsFormatKeyboardBrightness(
    uint8_t brightness, char value[kBrightnessValueSize],
    ConfigFileSetting* setting) {
  snprintf(value, kBrightnessValueSize, "%u", (unsigned)brightness);
  setting->key = kKeyboardBrightnessKey;
  setting->value = value;
}

bool CardSettingsRead(
    CardSettings* settings, const CardSettingsHooks* hooks,
    char problem[kConfigFileProblemLength + 1]) {
  CardSettingsParser parser;
  CardSettingsParserInit(&parser, settings, hooks);
  problem[0] = '\0';

  const ConfigFileResult result =
      ConfigFileRead(kCardSettingsPath, CardSettingsTakePair, &parser, problem);
  if (result == kConfigFileMissing) {
    problem[0] = '\0';
    return true;
  }
  bool ok = result != kConfigFileProblem;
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

bool CardSettingsUpdate(
    const ConfigFileSetting* settings, uint8_t num_settings,
    char problem[kConfigFileProblemLength + 1]) {
  problem[0] = '\0';
  const FRESULT dir = f_mkdir(kCardSettingsDir);
  if (dir != FR_OK && dir != FR_EXIST) {
    snprintf(problem, kConfigFileProblemLength + 1, "could not create yax86");
    return false;
  }
  return ConfigFileUpdate(kCardSettingsPath, settings, num_settings, problem);
}

bool CardSettingsSaveBootDefault(
    const char* name, char problem[kConfigFileProblemLength + 1]) {
  ConfigFileSetting setting;
  CardSettingsFormatBootDefault(name, &setting);
  return CardSettingsUpdate(&setting, 1, problem);
}

bool CardSettingsSaveBootDelay(
    uint8_t boot_delay, char problem[kConfigFileProblemLength + 1]) {
  char value[kBootDelayValueSize];
  ConfigFileSetting setting;
  CardSettingsFormatBootDelay(boot_delay, value, &setting);
  return CardSettingsUpdate(&setting, 1, problem);
}

bool CardSettingsSaveFont(
    const char* font_name, char problem[kConfigFileProblemLength + 1]) {
  ConfigFileSetting setting;
  CardSettingsFormatFont(font_name, &setting);
  return CardSettingsUpdate(&setting, 1, problem);
}

bool CardSettingsSaveDisplayTimeout(
    uint16_t seconds, char problem[kConfigFileProblemLength + 1]) {
  char value[kDisplayTimeoutValueSize];
  ConfigFileSetting setting;
  CardSettingsFormatDisplayTimeout(seconds, value, &setting);
  return CardSettingsUpdate(&setting, 1, problem);
}

bool CardSettingsSaveDisplayBrightness(
    uint8_t brightness, char problem[kConfigFileProblemLength + 1]) {
  char value[kBrightnessValueSize];
  ConfigFileSetting setting;
  CardSettingsFormatDisplayBrightness(brightness, value, &setting);
  return CardSettingsUpdate(&setting, 1, problem);
}

bool CardSettingsSaveKeyboardBrightness(
    uint8_t brightness, char problem[kConfigFileProblemLength + 1]) {
  char value[kBrightnessValueSize];
  ConfigFileSetting setting;
  CardSettingsFormatKeyboardBrightness(brightness, value, &setting);
  return CardSettingsUpdate(&setting, 1, problem);
}

bool CardSettingsSaveBrightness(
    uint8_t display_brightness, uint8_t keyboard_brightness,
    char problem[kConfigFileProblemLength + 1]) {
  char display_value[kBrightnessValueSize];
  char keyboard_value[kBrightnessValueSize];
  ConfigFileSetting pairs[2];
  CardSettingsFormatDisplayBrightness(
      display_brightness, display_value, &pairs[0]);
  CardSettingsFormatKeyboardBrightness(
      keyboard_brightness, keyboard_value, &pairs[1]);
  return CardSettingsUpdate(pairs, sizeof(pairs) / sizeof(pairs[0]), problem);
}
