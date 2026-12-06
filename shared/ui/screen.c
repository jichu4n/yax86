#include "shared/ui/screen.h"

#include <stddef.h>

// Markers for the results that open nothing, never shown.
const Screen kScreenBackMarker;
const Screen kScreenCloseMarker;

static const Screen* Top(const ScreenStack* stack) {
  return stack->screens[stack->depth - 1];
}

static bool IsScreen(const Screen* screen) {
  return screen != NULL && screen != &kScreenBackMarker &&
         screen != &kScreenCloseMarker;
}

bool ScreenStackShow(ScreenStack* stack, ScreenResult opened) {
  if (!IsScreen(opened.screen)) {
    return false;
  }
  stack->screens[0] = opened.screen;
  stack->depth = 1;
  *opened.screen->is_dirty = true;
  return true;
}

void ScreenStackHide(ScreenStack* stack) { stack->depth = 0; }

bool ScreenStackIsOpen(const ScreenStack* stack) { return stack->depth > 0; }

// Open or take off screens, as result says, and as the screens under one taken
// off say on resuming. Returns false only if pushing exceeds kScreenStackMax.
static bool Follow(ScreenStack* stack, ScreenResult result) {
  while (result.screen == &kScreenBackMarker) {
    if (--stack->depth == 0) {
      return true;
    }
    *Top(stack)->is_dirty = true;
    result =
        Top(stack)->on_resume != NULL ? Top(stack)->on_resume() : ScreenStays();
  }
  if (result.screen == NULL) {
    return true;
  }
  if (result.screen == &kScreenCloseMarker) {
    stack->depth = 0;
    return true;
  }
  if (stack->depth >= kScreenStackMax) {
    return false;
  }
  stack->screens[stack->depth++] = result.screen;
  *result.screen->is_dirty = true;
  return true;
}

bool ScreenStackHandleKey(ScreenStack* stack, UIKeyEvent event) {
  if (stack->depth == 0) {
    return true;
  }
  return Follow(stack, Top(stack)->on_key(event));
}

bool ScreenStackTick(ScreenStack* stack) {
  if (stack->depth == 0 || Top(stack)->on_tick == NULL) {
    return true;
  }
  return Follow(stack, Top(stack)->on_tick());
}

bool ScreenStackDraw(ScreenStack* stack, Box* box) {
  if (stack->depth == 0) {
    return false;
  }
  const Screen* top = Top(stack);
  if (!*top->is_dirty) {
    return false;
  }
  *top->is_dirty = false;
  top->on_draw(box);
  return true;
}

const char* ScreenStackHint(const ScreenStack* stack) {
  return stack->depth > 0 ? Top(stack)->hint() : "";
}

const char* ScreenStackPageName(const ScreenStack* stack) {
  return stack->depth > 0 ? Top(stack)->page_name() : "";
}
