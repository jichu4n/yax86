// PicoCalc wrapper over shared/ui/screen.h: holds the runtime's single screen
// stack and translates SouthbridgeKeyEvent into portable UIKeyEvent.
#ifndef YAX86_PICOCALC_SCREEN_H
#define YAX86_PICOCALC_SCREEN_H

#include "display.h"
#include "shared/ui/screen.h"
#include "southbridge.h"

// Show the screen an open function opened, alone, until it closes.
void ScreenShow(ScreenResult opened);

// Take every screen off now.
void ScreenHide(void);

// Whether a screen shows.
bool ScreenIsOpen(void);

// Translate a southbridge key event into a UIKeyEvent and deliver it to the
// screen on top.
void ScreenHandleKey(SouthbridgeKeyEvent key);

// Let the screen on top act on time passing.
void ScreenTick(void);

// Draw the screen on top into box if its dirty flag is set, clearing the flag.
bool ScreenDraw(DisplayBox* box);

// The keys of the screen on top, for the status bar.
const char* ScreenHint(void);

// The page showing, as the report gives it.
const char* ScreenPageName(void);

#endif  // YAX86_PICOCALC_SCREEN_H
