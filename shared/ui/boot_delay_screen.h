// Shared boot delay chooser screen: presets from "Start at once" (0) up to
// 1 minute (60) plus Never (kBootDelayNever). Selecting a preset writes it to
// *config->chosen and returns to the previous screen; going back leaves
// *config->chosen unchanged.
#ifndef YAX86_SHARED_UI_BOOT_DELAY_SCREEN_H
#define YAX86_SHARED_UI_BOOT_DELAY_SCREEN_H

#include <stdint.h>

#include "shared/ui/screen.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  // Value of boot_delay for boot_delay=never: show the launcher list and wait
  // for a key with no countdown.
  kBootDelayNever = UINT8_MAX,
};

typedef struct BootDelayScreenConfig {
  // Initial boot delay in seconds (0..60 or kBootDelayNever), and overwritten
  // with the chosen preset when the user selects one. Must outlive the open
  // screen.
  uint8_t* chosen;
  // Key legend for the status row, or NULL for kListBoxHint.
  const char* hint;
} BootDelayScreenConfig;

// Open the boot delay chooser screen.
ScreenResult BootDelayScreenOpen(const BootDelayScreenConfig* config);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_BOOT_DELAY_SCREEN_H
