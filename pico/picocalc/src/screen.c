#include "screen.h"

#include "pico/stdlib.h"

static ScreenStack g_stack;

static UIKeyEvent TranslateKey(SouthbridgeKeyEvent event) {
  UIKeyEvent ui = {
      .key = kUIKeyNone,
      .is_pressed = event.state != kSouthbridgeKeyReleased,
      .character = '\0',
  };
  switch (event.key) {
    case kKeyCodeUp:
      ui.key = kUIKeyUp;
      break;
    case kKeyCodeDown:
      ui.key = kUIKeyDown;
      break;
    case kKeyCodeLeft:
      ui.key = kUIKeyLeft;
      break;
    case kKeyCodeRight:
      ui.key = kUIKeyRight;
      break;
    case kKeyCodePageUp:
      ui.key = kUIKeyPageUp;
      break;
    case kKeyCodePageDown:
      ui.key = kUIKeyPageDown;
      break;
    case kKeyCodeEnter:
      ui.key = kUIKeyEnter;
      break;
    case kKeyCodeSpace:
      ui.key = kUIKeySpace;
      break;
    case kKeyCodeEsc:
      ui.key = kUIKeyEsc;
      break;
    case kKeyCodeBackspace:
      ui.key = kUIKeyBackspace;
      break;
    default:
      if (event.key >= 0x20 && event.key < 0x7F) {
        ui.key = kUIKeyChar;
        ui.character = (char)event.key;
      }
      break;
  }
  return ui;
}

void ScreenShow(ScreenResult opened) {
  if (!ScreenStackShow(&g_stack, opened)) {
    panic("no screen to show");
  }
}

void ScreenHide(void) { ScreenStackHide(&g_stack); }

bool ScreenIsOpen(void) { return ScreenStackIsOpen(&g_stack); }

void ScreenHandleKey(SouthbridgeKeyEvent key) {
  if (!ScreenStackHandleKey(&g_stack, TranslateKey(key))) {
    panic("screens nested past %d", kScreenStackMax);
  }
}

void ScreenTick(void) {
  if (!ScreenStackTick(&g_stack)) {
    panic("screens nested past %d", kScreenStackMax);
  }
}

bool ScreenDraw(DisplayBox* box) { return ScreenStackDraw(&g_stack, box); }

const char* ScreenHint(void) { return ScreenStackHint(&g_stack); }

const char* ScreenPageName(void) { return ScreenStackPageName(&g_stack); }
