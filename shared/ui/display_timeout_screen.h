// Shared display timeout chooser screen: presets from 30 seconds to 30 minutes
// plus Never (0). Selecting a preset writes it to *config->chosen and returns
// to the previous screen; going back leaves *config->chosen unchanged.
#ifndef YAX86_SHARED_UI_DISPLAY_TIMEOUT_SCREEN_H
#define YAX86_SHARED_UI_DISPLAY_TIMEOUT_SCREEN_H

#include <stdint.h>

#include "shared/ui/screen.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// Show the display timeout presets, with the preset matching or closest to
// *chosen selected. Choosing one writes it in seconds (0 for Never) to *chosen
// before going back. chosen must outlive the open screen.
ScreenResult DisplayTimeoutScreenOpen(uint16_t* chosen);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_DISPLAY_TIMEOUT_SCREEN_H
