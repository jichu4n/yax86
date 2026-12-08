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

// Show the boot delay presets, with the preset matching or closest to *chosen
// selected. Choosing one writes it (0..60 or kBootDelayNever) to *chosen
// before going back. chosen must outlive the open screen.
ScreenResult BootDelayScreenOpen(uint8_t* chosen);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_BOOT_DELAY_SCREEN_H
