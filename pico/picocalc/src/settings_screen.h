// Settings, from the list: a page of card-wide settings, System clock, Font,
// Display timeout and Boot delay.
#ifndef YAX86_PICOCALC_SETTINGS_SCREEN_H
#define YAX86_PICOCALC_SETTINGS_SCREEN_H

#include "settings.h"
#include "shared/ui/screen.h"

// Show Settings, for the settings read from the card. settings must outlive
// the screen, and its pages change and save it.
ScreenResult SettingsScreenOpen(Settings* settings);

#endif  // YAX86_PICOCALC_SETTINGS_SCREEN_H
