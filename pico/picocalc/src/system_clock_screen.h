// System clock, from Settings: the system clock applied at the next power on
// (250, 300 or 360MHz), saved to the card.
#ifndef YAX86_PICOCALC_SYSTEM_CLOCK_SCREEN_H
#define YAX86_PICOCALC_SYSTEM_CLOCK_SCREEN_H

#include "settings.h"
#include "shared/ui/screen.h"

// Show the system clock presets, with the one matching settings selected.
// settings must outlive the screen: choosing a preset saves it to the card and
// updates settings if saving succeeds.
ScreenResult SystemClockScreenOpen(Settings* settings);

#endif  // YAX86_PICOCALC_SYSTEM_CLOCK_SCREEN_H
