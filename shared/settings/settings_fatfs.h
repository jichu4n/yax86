// FatFs adapter for reading and updating `yax86/yax86.cfg` on an
// already-mounted FatFs volume.
#ifndef YAX86_SHARED_SETTINGS_SETTINGS_FATFS_H
#define YAX86_SHARED_SETTINGS_SETTINGS_FATFS_H

#include <stdbool.h>
#include <stdint.h>

#include "shared/settings/settings.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// Read `yax86/yax86.cfg` on a mounted FatFs volume into settings.
//
// Always initializes settings to defaults first. If the file is missing,
// clears problem and returns true with defaults. After parsing, validates that
// a non-empty boot_default refers to an existing VM (`yax86/vm/NAME/vm.cfg`);
// if not, clears boot_default and describes the problem (keeping any earlier
// parse problem). Returns false, with the first problem described, if the file
// could not be read, had a malformed line or invalid value, or named a
// nonexistent boot_default VM.
bool CardSettingsFatFsRead(
    CardSettings* settings, const CardSettingsHooks* hooks,
    char problem[kConfigFileProblemLength + 1]);

// Ensure `yax86` exists and update `yax86/yax86.cfg` on a mounted FatFs volume
// through ConfigFileFatFsUpdate().
bool CardSettingsFatFsUpdate(
    const ConfigFileSetting* settings, uint8_t num_settings,
    char problem[kConfigFileProblemLength + 1]);

// Convenience wrappers around CardSettingsFatFsUpdate() for individual
// settings (and both brightness keys together).
bool CardSettingsFatFsSaveBootDefault(
    const char* name, char problem[kConfigFileProblemLength + 1]);
bool CardSettingsFatFsSaveBootDelay(
    uint8_t boot_delay, char problem[kConfigFileProblemLength + 1]);
bool CardSettingsFatFsSaveFont(
    const char* font_name, char problem[kConfigFileProblemLength + 1]);
bool CardSettingsFatFsSaveDisplayTimeout(
    uint16_t seconds, char problem[kConfigFileProblemLength + 1]);
bool CardSettingsFatFsSaveDisplayBrightness(
    uint8_t brightness, char problem[kConfigFileProblemLength + 1]);
bool CardSettingsFatFsSaveKeyboardBrightness(
    uint8_t brightness, char problem[kConfigFileProblemLength + 1]);
bool CardSettingsFatFsSaveBrightness(
    uint8_t display_brightness, uint8_t keyboard_brightness,
    char problem[kConfigFileProblemLength + 1]);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_SETTINGS_SETTINGS_FATFS_H
