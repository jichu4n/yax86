// Display power, inactivity timeout, wake-key swallowing, and active backlight
// levels shared between the T-Deck's launcher mode and emulator mode.
//
// A key press while the panel is off wakes it and is swallowed along with its
// release, so waking never acts on a screen nobody could see; a release of a
// key held before the panel went off still reaches the caller.
#ifndef YAX86_TDECK_DISPLAY_POWER_H
#define YAX86_TDECK_DISPLAY_POWER_H

#include <stdbool.h>
#include <stdint.h>

#include "core/util.h"
#include "keyboard.h"
#include "settings.h"

// Initialize timeout and backlight levels from settings and reset the
// inactivity timer.
void DisplayPowerApplySettings(const Settings* settings);

// Reset the inactivity timer to now.
void DisplayPowerResetTimer(void);

// Turn the display and keyboard backlight on or off, logging display_on /
// display_off through logger.
void DisplayPowerSetOn(bool is_on, YLogger* logger);

bool DisplayPowerIsOn(void);
uint16_t DisplayPowerGetTimeout(void);
uint8_t DisplayPowerGetDisplayBacklight(void);
uint8_t DisplayPowerGetKeyboardBacklight(void);

// Update the display timeout or active backlight levels immediately.
void DisplayPowerSetTimeout(uint16_t seconds);
void DisplayPowerSetDisplayBacklight(uint8_t level);
void DisplayPowerSetKeyboardBacklight(uint8_t level);

// Track wake keys and inactivity for event. Returns true if event woke the
// panel (or released a waking key) and should be swallowed by the caller.
bool DisplayPowerConsumeWakeKey(KeyboardEvent event, YLogger* logger);

// Blank the panel if can_blank is true and the inactivity timeout has expired.
void DisplayPowerTick(bool can_blank, YLogger* logger);

#endif  // YAX86_TDECK_DISPLAY_POWER_H
