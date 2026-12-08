#include "shared/settings/settings_fatfs.h"

#include <stdio.h>

#include "ff.h"
#include "shared/config/config_file_fatfs.h"
#include "shared/fs/fs_fatfs.h"

bool CardSettingsFatFsRead(
    CardSettings* settings, const CardSettingsHooks* hooks,
    char problem[kConfigFileProblemLength + 1]) {
  CardSettingsParser parser;
  CardSettingsParserInit(&parser, settings, hooks);
  problem[0] = '\0';

  const ConfigFileResult result = ConfigFileFatFsRead(
      kCardSettingsPath, CardSettingsTakePair, &parser, problem);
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

bool CardSettingsFatFsUpdate(
    const ConfigFileSetting* settings, uint8_t num_settings,
    char problem[kConfigFileProblemLength + 1]) {
  problem[0] = '\0';
  const FRESULT dir = f_mkdir(kCardSettingsDir);
  if (dir != FR_OK && dir != FR_EXIST) {
    snprintf(problem, kConfigFileProblemLength + 1, "could not create yax86");
    return false;
  }
  return ConfigFileFatFsUpdate(
      kCardSettingsPath, settings, num_settings, problem);
}

bool CardSettingsFatFsSaveBootDefault(
    const char* name, char problem[kConfigFileProblemLength + 1]) {
  ConfigFileSetting setting;
  CardSettingsFormatBootDefault(name, &setting);
  return CardSettingsFatFsUpdate(&setting, 1, problem);
}

bool CardSettingsFatFsSaveBootDelay(
    uint8_t boot_delay, char problem[kConfigFileProblemLength + 1]) {
  char value[kCardSettingsBootDelayValueSize];
  ConfigFileSetting setting;
  CardSettingsFormatBootDelay(boot_delay, value, &setting);
  return CardSettingsFatFsUpdate(&setting, 1, problem);
}

bool CardSettingsFatFsSaveFont(
    const char* font_name, char problem[kConfigFileProblemLength + 1]) {
  ConfigFileSetting setting;
  CardSettingsFormatFont(font_name, &setting);
  return CardSettingsFatFsUpdate(&setting, 1, problem);
}

bool CardSettingsFatFsSaveDisplayTimeout(
    uint16_t seconds, char problem[kConfigFileProblemLength + 1]) {
  char value[kCardSettingsDisplayTimeoutValueSize];
  ConfigFileSetting setting;
  CardSettingsFormatDisplayTimeout(seconds, value, &setting);
  return CardSettingsFatFsUpdate(&setting, 1, problem);
}

bool CardSettingsFatFsSaveDisplayBrightness(
    uint8_t brightness, char problem[kConfigFileProblemLength + 1]) {
  char value[kCardSettingsBrightnessValueSize];
  ConfigFileSetting setting;
  CardSettingsFormatDisplayBrightness(brightness, value, &setting);
  return CardSettingsFatFsUpdate(&setting, 1, problem);
}

bool CardSettingsFatFsSaveKeyboardBrightness(
    uint8_t brightness, char problem[kConfigFileProblemLength + 1]) {
  char value[kCardSettingsBrightnessValueSize];
  ConfigFileSetting setting;
  CardSettingsFormatKeyboardBrightness(brightness, value, &setting);
  return CardSettingsFatFsUpdate(&setting, 1, problem);
}

bool CardSettingsFatFsSaveBrightness(
    uint8_t display_brightness, uint8_t keyboard_brightness,
    char problem[kConfigFileProblemLength + 1]) {
  char display_value[kCardSettingsBrightnessValueSize];
  char keyboard_value[kCardSettingsBrightnessValueSize];
  ConfigFileSetting pairs[2];
  CardSettingsFormatDisplayBrightness(
      display_brightness, display_value, &pairs[0]);
  CardSettingsFormatKeyboardBrightness(
      keyboard_brightness, keyboard_value, &pairs[1]);
  return CardSettingsFatFsUpdate(
      pairs, sizeof(pairs) / sizeof(pairs[0]), problem);
}
