// The card's settings, `yax86/yax86.cfg`, in the same logfmt form as on the
// PicoCalc:
//
//   boot_default=DOS330
//   boot_delay=5
//   font=ymini
//   display_timeout=120
//   display_brightness=255
//   volume=50
//   keyboard_brightness=0
//
// Settings the file leaves out keep their defaults, as does every setting if
// there is no card, no FAT volume, or no file. A font name the T-Deck does not
// have is ignored with a warning, keeping the default. display_brightness uses
// the shared 1..255 scale so one card works on both boards, mapped onto the
// T-Deck's 1..kLcdMaxBacklight (16) backlight steps; volume is 0 (muted) to
// 100. Keys specific to other boards (such as system_clock_mhz) or unknown
// keys are logged and skipped.
#ifndef YAX86_TDECK_SETTINGS_H
#define YAX86_TDECK_SETTINGS_H

#include <stdbool.h>
#include <stdint.h>

#include "lcd.h"
#include "shared/fonts/font_4x9.h"
#include "shared/settings/settings.h"
#include "speaker.h"

enum {
  // Default T-Deck display (1..kLcdMaxBacklight), volume (0..100), and
  // keyboard (0..255) levels when yax86.cfg does not name them.
  kSettingsDefaultDisplayBacklight = kLcdMaxBacklight,
  kSettingsDefaultVolume = kSpeakerDefaultVolume,
  kSettingsDefaultKeyboardBacklight = kCardSettingsDefaultKeyboardBrightness,
};

typedef struct Settings {
  // The VM to boot automatically, or empty for the first VM listed.
  char boot_default[kVMNameLength + 1];
  uint8_t boot_delay;
  Font4x9 font;
  uint16_t display_timeout;
  // T-Deck display backlight level, 1 to kLcdMaxBacklight.
  uint8_t display_backlight;
  // PC speaker volume, 0 (muted) to kSpeakerMaxVolume.
  uint8_t volume;
  // Keyboard backlight level, 0 to 255.
  uint8_t keyboard_backlight;
  bool has_display_backlight;
  bool has_keyboard_backlight;
} Settings;

// Read `yax86/yax86.cfg` into settings on the startup task (where FatFs runs).
// Always initializes settings to defaults first. Returns false, with the
// problem described and logged as settings_problem, if the file could not be
// read or has a bad line or value.
bool SettingsRead(
    Settings* settings, char problem[kConfigFileProblemLength + 1]);

// Save each setting to `yax86/yax86.cfg` on the startup task through
// CardSettingsFatFsUpdate(). SettingsSaveBootDefault() updates settings only on
// success; the rest update settings immediately because the change is already
// active in memory.
bool SettingsSaveBootDefault(
    Settings* settings, const char* name,
    char problem[kConfigFileProblemLength + 1]);
bool SettingsSaveBootDelay(
    Settings* settings, uint8_t boot_delay,
    char problem[kConfigFileProblemLength + 1]);
bool SettingsSaveFont(
    Settings* settings, Font4x9 font,
    char problem[kConfigFileProblemLength + 1]);
bool SettingsSaveDisplayTimeout(
    Settings* settings, uint16_t seconds,
    char problem[kConfigFileProblemLength + 1]);
bool SettingsSaveDisplayBacklight(
    Settings* settings, uint8_t level,
    char problem[kConfigFileProblemLength + 1]);
bool SettingsSaveVolume(
    Settings* settings, uint8_t volume,
    char problem[kConfigFileProblemLength + 1]);
bool SettingsSaveKeyboardBacklight(
    Settings* settings, uint8_t level,
    char problem[kConfigFileProblemLength + 1]);

#endif  // YAX86_TDECK_SETTINGS_H
