// A caller-owned stack of modal text-UI screens. Each screen handles portable
// UIKeyEvent input, optional periodic ticks, drawing into a Box, and optional
// resume callbacks when a child screen closes.
#ifndef YAX86_SHARED_UI_SCREEN_H
#define YAX86_SHARED_UI_SCREEN_H

#include <stdbool.h>
#include <stdint.h>

#include "shared/ui/box.h"
#include "shared/ui/list_box.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  // Maximum nesting depth of open screens.
  kScreenStackMax = 8,
};

typedef struct Screen Screen;

// What a key, tick, or resume led a screen to: nothing, a screen to push on
// top, popping the top screen, or closing every screen. Kept as one pointer so
// it returns in a register.
typedef struct ScreenResult {
  const Screen* screen;
} ScreenResult;

struct Screen {
  // Called with each UI key event while this screen is on top.
  ScreenResult (*on_key)(UIKeyEvent event);
  // Called every pass of the menu loop, or NULL.
  ScreenResult (*on_tick)(void);
  // Called to draw the screen into box after its dirty flag was set.
  void (*on_draw)(Box* box);
  // Called when a child screen pops back to this one, or NULL.
  ScreenResult (*on_resume)(void);
  // Key legend for the status row, as Key=Action pairs.
  const char* (*hint)(void);
  // The page's name for debug reports.
  const char* (*page_name)(void);
  // Dirty flag set by the stack on open/resume and by the screen on change.
  bool* is_dirty;
};

typedef struct ScreenStack {
  const Screen* screens[kScreenStackMax];
  uint8_t depth;
} ScreenStack;

extern const Screen kScreenBackMarker;
extern const Screen kScreenCloseMarker;

// Nothing for the stack to do.
static inline ScreenResult ScreenStays(void) { return (ScreenResult){0}; }

// Push screen on top of the stack.
static inline ScreenResult ScreenOpen(const Screen* screen) {
  return (ScreenResult){screen};
}

// Pop the top screen and resume the one under it (or close if at bottom).
static inline ScreenResult ScreenBack(void) {
  return (ScreenResult){&kScreenBackMarker};
}

// Close every screen on the stack.
static inline ScreenResult ScreenClose(void) {
  return (ScreenResult){&kScreenCloseMarker};
}

// Show opened as the sole screen on stack. Returns false if opened is not a
// screen.
bool ScreenStackShow(ScreenStack* stack, ScreenResult opened);

// Clear every screen from stack.
void ScreenStackHide(ScreenStack* stack);

// Whether any screen is open on stack.
bool ScreenStackIsOpen(const ScreenStack* stack);

// Deliver event to the top screen and apply its returned transition. Returns
// false if a transition tried to push past kScreenStackMax.
bool ScreenStackHandleKey(ScreenStack* stack, UIKeyEvent event);

// Tick the top screen (if it defines on_tick) and apply its transition.
// Returns false if a transition tried to push past kScreenStackMax.
bool ScreenStackTick(ScreenStack* stack);

// Draw the top screen into box if its dirty flag is set, clearing the flag.
// Returns whether it drew.
bool ScreenStackDraw(ScreenStack* stack, Box* box);

// The top screen's hint string, or "" if no screen is open.
const char* ScreenStackHint(const ScreenStack* stack);

// The top screen's report page name, or "" if no screen is open.
const char* ScreenStackPageName(const ScreenStack* stack);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_SCREEN_H
