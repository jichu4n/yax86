// The card's settings (`yax86/yax86.cfg`):
//
//   boot_default=DOS330
//   boot_delay=5
//   font=ymini
//   display_timeout=120
//   display_brightness=255
//   keyboard_brightness=0
//
// Pure parsing, validation, and formatting without FatFs; file I/O lives in
// settings_fatfs.h. Board-specific font tables and extra keys are passed in
// through CardSettingsHooks.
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
  kSettingsDefaultBootDelay = 5,
  kSettingsMaxBootDelay = 60,
  // Value of CardSettings.boot_delay for boot_delay=never: show the list and
  // wait for a key with no countdown. Outside 0 to kSettingsMaxBootDelay, and
  // never a number of seconds.
  kSettingsBootDelayNever = UINT8_MAX,

  // How long the display stays on with no key pressed, in seconds, without
  // settings, and at most; 0 keeps it on.
  kSettingsDefaultDisplayTimeout = 120,
  kSettingsMaxDisplayTimeout = 3600,

  // Active display and keyboard brightness range in yax86.cfg. Display
  // brightness is at least 1 so an active display is never completely dark.
  kSettingsMinDisplayBrightness = 1,
  kSettingsMaxBrightness = 255,
  kSettingsDefaultDisplayBrightness = 255,
  kSettingsDefaultKeyboardBrightness = 0,

  // Buffer sizes (including NUL) for formatted numeric setting values.
  kSettingsBootDelayValueSize = 6,
  kSettingsDisplayTimeoutValueSize = 8,
  kSettingsBrightnessValueSize = 4,
};

// The card's settings folder (`yax86`) and file (`yax86/yax86.cfg`).
extern const char kSettingsDir[];
extern const char kSettingsPath[];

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
  // Key is known, but its value is invalid; problem has been described.
  kCardSettingsKeyProblem,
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
      const char* key, const char* value, void* context,
      char problem[kConfigFileProblemLength + 1]);
  // Called for unrecognized keys or ignored named values, if non-NULL.
  CardSettingsOnIgnored on_ignored;
  void* context;
} CardSettingsHooks;

// Parser state passed as context to CardSettingsTakePair().
typedef struct CardSettingsParser {
  CardSettings* settings;
  CardSettingsHooks hooks;
} CardSettingsParser;

// Reset settings to defaults (empty boot_default, 5s boot_delay, 120s
// display_timeout, 255 display_brightness, 0 keyboard_brightness, neither
// brightness marked present).
void CardSettingsInit(CardSettings* settings);

// Prepare parser for reading into settings (calling CardSettingsInit() first).
// hooks may be NULL.
void CardSettingsParserInit(
    CardSettingsParser* parser, CardSettings* settings,
    const CardSettingsHooks* hooks);

// ConfigFileTakePair callback taking a CardSettingsParser* as context.
bool CardSettingsTakePair(
    const char* key, const char* value, void* context,
    char problem[kConfigFileProblemLength + 1]);

// Parse NUL-terminated yax86.cfg text in place into settings. Unknown keys and
// unrecognized named values (font or take_extra's kCardSettingsKeyIgnoredValue)
// are reported to hooks->on_ignored (if non-NULL) and leave their defaults in
// place. Returns false, with the first problem described, if a line is
// malformed or a strict setting is invalid; later valid lines are still read
// into settings.
bool CardSettingsParse(
    char* text, CardSettings* settings, const CardSettingsHooks* hooks,
    char problem[kConfigFileProblemLength + 1]);

// Format individual settings into ConfigFileSetting entries for
// ConfigFileFormatUpdate() / ConfigFileFatFsUpdate().
void CardSettingsFormatBootDefault(
    const char* name, ConfigFileSetting* setting);
void CardSettingsFormatBootDelay(
    uint8_t boot_delay, char value[kSettingsBootDelayValueSize],
    ConfigFileSetting* setting);
void CardSettingsFormatFont(const char* font_name, ConfigFileSetting* setting);
void CardSettingsFormatDisplayTimeout(
    uint16_t seconds, char value[kSettingsDisplayTimeoutValueSize],
    ConfigFileSetting* setting);
void CardSettingsFormatDisplayBrightness(
    uint8_t brightness, char value[kSettingsBrightnessValueSize],
    ConfigFileSetting* setting);
void CardSettingsFormatKeyboardBrightness(
    uint8_t brightness, char value[kSettingsBrightnessValueSize],
    ConfigFileSetting* setting);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_SETTINGS_SETTINGS_H
