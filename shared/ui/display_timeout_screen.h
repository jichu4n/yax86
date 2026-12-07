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

typedef struct DisplayTimeoutScreenConfig {
  // Initial timeout in seconds (0 for never), and overwritten with the chosen
  // preset when the user selects one. Must outlive the open screen.
  uint16_t* chosen;
  // Key legend for the status row, or NULL for kListBoxHint.
  const char* hint;
} DisplayTimeoutScreenConfig;

// Open the display timeout chooser screen.
ScreenResult DisplayTimeoutScreenOpen(const DisplayTimeoutScreenConfig* config);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_DISPLAY_TIMEOUT_SCREEN_H
