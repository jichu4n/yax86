// The card's settings (`yax86/yax86.cfg`) on a mounted FatFs volume:
//
//   boot_default=DOS330
//   boot_delay=5
//   font=ymini
//   display_timeout=120
//   display_brightness=255
//   keyboard_brightness=0
//
// Board-specific font tables and extra keys are passed in through
// CardSettingsHooks.
#ifndef YAX86_SHARED_SETTINGS_SETTINGS_H
#define YAX86_SHARED_SETTINGS_SETTINGS_H

#include <stdbool.h>
#include <stdint.h>

#include "shared/config/config_file.h"
#include "shared/vm/vm_config.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  // How long the launcher list waits for a key before starting the default VM,
  // in seconds, without settings, and at most.
  kCardSettingsDefaultBootDelay = 5,
  kCardSettingsMaxBootDelay = 60,
  // Value of CardSettings.boot_delay for boot_delay=never: show the list and
  // wait for a key with no countdown. Outside 0 to kCardSettingsMaxBootDelay,
  // and never a number of seconds.
  kCardSettingsBootDelayNever = UINT8_MAX,

  // How long the display stays on with no key pressed, in seconds, without
  // settings, and at most; 0 keeps it on.
  kCardSettingsDefaultDisplayTimeout = 120,
  kCardSettingsMaxDisplayTimeout = 3600,

  // Active display and keyboard brightness range in yax86.cfg. Display
  // brightness is at least 1 so an active display is never completely dark.
  kCardSettingsMinDisplayBrightness = 1,
  kCardSettingsMaxBrightness = 255,
  kCardSettingsDefaultDisplayBrightness = 255,
  kCardSettingsDefaultKeyboardBrightness = 0,
};

// The card's settings folder (`yax86`) and file (`yax86/yax86.cfg`).
extern const char kCardSettingsDir[];
extern const char kCardSettingsPath[];

// The board-independent settings stored in `yax86/yax86.cfg`.
typedef struct CardSettings {
  // The name of the VM to highlight and start, or empty for the first listed.
  char boot_default[kVMNameLength + 1];
  uint8_t boot_delay;
  uint16_t display_timeout;
  uint8_t display_brightness;
  uint8_t keyboard_brightness;
  // Whether yax86/yax86.cfg named each brightness.
  bool has_display_brightness;
  bool has_keyboard_brightness;
} CardSettings;

// Result returned by CardSettingsHooks.take_extra for a key not handled by
// CardSettings itself.
typedef enum CardSettingsKeyResult {
  // Key is not recognized by the hook; report via on_ignored with value ==
  // NULL.
  kCardSettingsKeyUnknown = 0,
  // Key and value were accepted.
  kCardSettingsKeyHandled,
  // Key is known, but its named value is unrecognized; report via on_ignored
  // with value != NULL and keep the default.
  kCardSettingsKeyIgnoredValue,
} CardSettingsKeyResult;

// Optional callback notified when yax86.cfg contains an unrecognized key
// (value == NULL) or an unrecognized named value for a known key
// (value != NULL).
typedef void (*CardSettingsOnIgnored)(
    const char* key, const char* value, void* context);

// Optional board callbacks for parsing yax86.cfg.
typedef struct CardSettingsHooks {
  // Called for each key=value pair before validation, if non-NULL.
  void (*on_pair)(const char* key, const char* value, void* context);
  // Called for the "font" key, if non-NULL. Return true if the font name was
  // recognized and stored, or false to report it via on_ignored and keep the
  // default.
  bool (*take_font)(const char* value, void* context);
  // Called for keys not handled by CardSettings, if non-NULL.
  CardSettingsKeyResult (*take_extra)(
      const char* key, const char* value, void* context);
  // Called for unrecognized keys or ignored named values, if non-NULL.
  CardSettingsOnIgnored on_ignored;
  void* context;
} CardSettingsHooks;

// Reset settings to defaults (empty boot_default, 5s boot_delay, 120s
// display_timeout, 255 display_brightness, 0 keyboard_brightness, neither
// brightness marked present).
void CardSettingsInit(CardSettings* settings);

// Read `yax86/yax86.cfg` on a mounted FatFs volume into settings.
//
// Always initializes settings to defaults first. If the file is missing,
// clears problem and returns true with defaults. Unknown keys and unrecognized
// named values (font or take_extra's kCardSettingsKeyIgnoredValue) are reported
// to hooks->on_ignored (if non-NULL) and leave their defaults in place. After
// parsing, validates that a non-empty boot_default refers to an existing VM
// (`yax86/vm/NAME/vm.cfg`); if not, clears boot_default and describes the
// problem (keeping any earlier parse problem). Returns false, with the first
// problem described, if the file could not be read, had a malformed line or
// invalid value, or named a nonexistent boot_default VM.
bool CardSettingsRead(
    CardSettings* settings, const CardSettingsHooks* hooks,
    char problem[kConfigFileProblemLength + 1]);

// Ensure `yax86` exists and update `yax86/yax86.cfg` on a mounted FatFs volume
// through ConfigFileUpdate().
bool CardSettingsUpdate(
    const ConfigFileSetting* settings, uint8_t num_settings,
    char problem[kConfigFileProblemLength + 1]);

// Convenience wrappers around CardSettingsUpdate() for individual settings
// (and both brightness keys together).
bool CardSettingsSaveBootDefault(
    const char* name, char problem[kConfigFileProblemLength + 1]);
bool CardSettingsSaveBootDelay(
    uint8_t boot_delay, char problem[kConfigFileProblemLength + 1]);
bool CardSettingsSaveFont(
    const char* font_name, char problem[kConfigFileProblemLength + 1]);
bool CardSettingsSaveDisplayTimeout(
    uint16_t seconds, char problem[kConfigFileProblemLength + 1]);
bool CardSettingsSaveDisplayBrightness(
    uint8_t brightness, char problem[kConfigFileProblemLength + 1]);
bool CardSettingsSaveKeyboardBrightness(
    uint8_t brightness, char problem[kConfigFileProblemLength + 1]);
bool CardSettingsSaveBrightness(
    uint8_t display_brightness, uint8_t keyboard_brightness,
    char problem[kConfigFileProblemLength + 1]);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_SETTINGS_SETTINGS_H
