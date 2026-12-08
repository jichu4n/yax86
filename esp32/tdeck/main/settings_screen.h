// The T-Deck's Settings screen and standalone Display brightness / Volume /
// Keyboard backlight choosers (reused by both the launcher and the in-VM menu).
#ifndef YAX86_TDECK_SETTINGS_SCREEN_H
#define YAX86_TDECK_SETTINGS_SCREEN_H

#include <stdbool.h>

#include "core/platform.h"
#include "settings.h"
#include "shared/ui/screen.h"

typedef struct SettingsScreenConfig {
  // The settings read from yax86/yax86.cfg, updated in memory and saved when
  // changed. Must outlive the open screen.
  Settings* settings;
  // The calling task's logger (startup task in the launcher, emulator task in
  // the in-VM menu).
  YLogger* logger;
  // Optional check run before saving to yax86/yax86.cfg (for example, waiting
  // for the startup read test and checking whether an SD card is mounted).
  // NULL means the card is ready to save. When this returns false, hardware
  // level changes still apply live for the current session without writing to
  // disk.
  bool (*can_save)(void);
  // Whether hardware choosers draw at the full list height (true in the
  // launcher, where no guest screen sits behind the box) or size tightly to
  // their presets (false in the in-VM menu).
  bool is_list_sized;
  // Optional callback to show a problem message on the status row.
  void (*on_problem)(void* context, const char* message);
  void* context;
} SettingsScreenConfig;

// Open the T-Deck Settings screen.
ScreenResult SettingsScreenOpen(const SettingsScreenConfig* config);

// Open the Display brightness, Volume, or Keyboard backlight chooser directly
// (for the in-VM menu). Moving through the presets previews each level live;
// backing out restores the level that was active on entry.
ScreenResult DisplayBrightnessScreenOpen(const SettingsScreenConfig* config);
ScreenResult VolumeScreenOpen(const SettingsScreenConfig* config);
ScreenResult KeyboardBacklightScreenOpen(const SettingsScreenConfig* config);

// If a hardware chooser is closed abruptly (such as via the in-VM menu
// hotkey), restore the level that was active before the live preview.
void SettingsScreenCancelPreview(void);

#endif  // YAX86_TDECK_SETTINGS_SCREEN_H
