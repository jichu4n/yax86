#include "shared/settings/settings.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "core/util.h"

const char kSettingsDir[] = "yax86";
const char kSettingsPath[] = "yax86/yax86.cfg";

static const char kBootDefaultKey[] = "boot_default";
static const char kBootDelayKey[] = "boot_delay";
static const char kBootDelayNeverValue[] = "never";
static const char kFontKey[] = "font";
static const char kDisplayTimeoutKey[] = "display_timeout";
static const char kDisplayBrightnessKey[] = "display_brightness";
static const char kKeyboardBrightnessKey[] = "keyboard_brightness";

void CardSettingsInit(CardSettings* settings) {
  settings->boot_default[0] = '\0';
  settings->boot_delay = kSettingsDefaultBootDelay;
  settings->display_timeout = kSettingsDefaultDisplayTimeout;
  settings->display_brightness = kSettingsDefaultDisplayBrightness;
  settings->keyboard_brightness = kSettingsDefaultKeyboardBrightness;
  settings->has_display_brightness = false;
  settings->has_keyboard_brightness = false;
}

void CardSettingsParserInit(
    CardSettingsParser* parser, CardSettings* settings,
    const CardSettingsHooks* hooks) {
  static const CardSettingsHooks kEmptyHooks = {0};
  CardSettingsInit(settings);
  parser->settings = settings;
  parser->hooks = hooks != NULL ? *hooks : kEmptyHooks;
}

bool CardSettingsTakePair(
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
    settings->display_brightness = (uint8_t)brightness;
    settings->has_display_brightness = true;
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
    settings->keyboard_brightness = (uint8_t)brightness;
    settings->has_keyboard_brightness = true;
    return true;
  }
  if (parser->hooks.take_extra != NULL) {
    const CardSettingsKeyResult extra =
        parser->hooks.take_extra(key, value, parser->hooks.context, problem);
    if (extra == kCardSettingsKeyHandled) {
      return true;
    }
    if (extra == kCardSettingsKeyIgnoredValue) {
      if (parser->hooks.on_ignored != NULL) {
        parser->hooks.on_ignored(key, value, parser->hooks.context);
      }
      return true;
    }
    if (extra == kCardSettingsKeyProblem) {
      return false;
    }
  }
  // Ignore keys meant for other boards or later firmware.
  if (parser->hooks.on_ignored != NULL) {
    parser->hooks.on_ignored(key, NULL, parser->hooks.context);
  }
  return true;
}

bool CardSettingsParse(
    char* text, CardSettings* settings, const CardSettingsHooks* hooks,
    char problem[kConfigFileProblemLength + 1]) {
  CardSettingsParser parser;
  CardSettingsParserInit(&parser, settings, hooks);
  return ConfigFileParse(text, CardSettingsTakePair, &parser, problem);
}

void CardSettingsFormatBootDefault(
    const char* name, ConfigFileSetting* setting) {
  setting->key = kBootDefaultKey;
  setting->value = name;
}

void CardSettingsFormatBootDelay(
    uint8_t boot_delay, char value[kSettingsBootDelayValueSize],
    ConfigFileSetting* setting) {
  if (boot_delay == kSettingsBootDelayNever) {
    snprintf(value, kSettingsBootDelayValueSize, "%s", kBootDelayNeverValue);
  } else {
    snprintf(value, kSettingsBootDelayValueSize, "%u", (unsigned)boot_delay);
  }
  setting->key = kBootDelayKey;
  setting->value = value;
}

void CardSettingsFormatFont(const char* font_name, ConfigFileSetting* setting) {
  setting->key = kFontKey;
  setting->value = font_name;
}

void CardSettingsFormatDisplayTimeout(
    uint16_t seconds, char value[kSettingsDisplayTimeoutValueSize],
    ConfigFileSetting* setting) {
  snprintf(value, kSettingsDisplayTimeoutValueSize, "%u", (unsigned)seconds);
  setting->key = kDisplayTimeoutKey;
  setting->value = value;
}

void CardSettingsFormatDisplayBrightness(
    uint8_t brightness, char value[kSettingsBrightnessValueSize],
    ConfigFileSetting* setting) {
  snprintf(value, kSettingsBrightnessValueSize, "%u", (unsigned)brightness);
  setting->key = kDisplayBrightnessKey;
  setting->value = value;
}

void CardSettingsFormatKeyboardBrightness(
    uint8_t brightness, char value[kSettingsBrightnessValueSize],
    ConfigFileSetting* setting) {
  snprintf(value, kSettingsBrightnessValueSize, "%u", (unsigned)brightness);
  setting->key = kKeyboardBrightnessKey;
  setting->value = value;
}
