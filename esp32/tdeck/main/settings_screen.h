// The T-Deck's launcher Settings screen, composing the shared Display timeout
// and Boot delay screens alongside T-Deck's 4x9 Font, Display brightness, and
// Keyboard backlight choosers.
#ifndef YAX86_TDECK_SETTINGS_SCREEN_H
#define YAX86_TDECK_SETTINGS_SCREEN_H

#include "settings.h"
#include "shared/ui/screen.h"

typedef struct SettingsScreenConfig {
  // The settings read from yax86/yax86.cfg, updated in memory and saved when
  // changed. Must outlive the open screen.
  Settings* settings;
  // Optional callback to show a problem message on the launcher's status row.
  void (*on_problem)(void* context, const char* message);
  void* context;
} SettingsScreenConfig;

// Open the T-Deck Settings screen.
ScreenResult SettingsScreenOpen(const SettingsScreenConfig* config);

#endif  // YAX86_TDECK_SETTINGS_SCREEN_H
