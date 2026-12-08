// Turns the T-Deck's physical keys into the set 1 scancodes a PC/XT keyboard
// sends, and keys named by a host into the physical keys that type them.
//
// The layout (#215):
//
//   letters, Space, Enter, Backspace, Shift, Alt   as on a PC
//   Mic                  Ctrl
//   $ held               Fn: W E R S D F Z X C Mic are F1 to F10 (the keys
//                        whose symbol is that digit), Space Tab, Backspace
//                        Del, Enter Ins, A Caps Lock, N Num Lock, L Scroll
//                        Lock, B Ctrl-Break, the trackball Home, End, Page Up
//                        and Down. Tapped alone, $ types $.
//   Sym held             the symbol printed on each key, Mic 0
//   Sym and Shift held   ~ ` { [ ] } % ^ & = \ | < > on Q W R T Y U D F Z O G
//                        H N M, each beside the symbol it pairs with
//   trackball            arrows; its click is Esc
//
// A symbol is typed as the PC key that types it, with Shift pressed or let go
// around it as the PC needs, whatever Shift the T-Deck has held. So are the
// arrows and the keypad keys, which on a PC/XT Shift would turn into digits.
// A held key repeats from 500ms, ten times a second; modifiers and locks do
// not.
#ifndef YAX86_TDECK_KEYMAP_H
#define YAX86_TDECK_KEYMAP_H

#include <stdbool.h>
#include <stdint.h>

#include "keyboard.h"
#include "shared/ui/list_box.h"

enum {
  // The most scancodes one event or repeat turns into: a symbol with both
  // Shifts let go around it and pressed again.
  kKeymapMaxScancodes = 8,
};

typedef struct KeymapOutput {
  uint8_t scancodes[kKeymapMaxScancodes];
  uint8_t num_scancodes;
} KeymapOutput;

// Which layer keys and modifiers are held, for the status row.
typedef struct KeymapHeld {
  bool is_sym;
  bool is_fn;
  bool is_ctrl;
  bool is_alt;
  bool is_shift;
} KeymapHeld;

// Translate one physical key event.
KeymapOutput KeymapHandleEvent(KeyboardEvent event, uint32_t now_ms);

// The held key's repeat, if one is due.
KeymapOutput KeymapTick(uint32_t now_ms);

KeymapHeld KeymapGetHeld(void);

typedef enum KeymapTypingAction {
  // Press and release.
  kKeymapTap = 0,
  kKeymapPress,
  kKeymapRelease,
} KeymapTypingAction;

typedef enum KeymapTypingResult {
  kKeymapQueued = 0,
  kKeymapUnknownKey,
  kKeymapQueueFull,
} KeymapTypingResult;

// Queue the physical keys that type a key a host names, as the key debug
// command does. A name is a PC key's - f1 to f10, esc, enter, tab, backspace,
// delete, insert, home, end, pageup, pagedown, up, down, left, right, break,
// shift, rshift, ctrl, alt, capslock, numlock, scrolllock, space - a single
// printable character, typed whole, so "A" is Shift and A and "\" is Sym,
// Shift and G; or a T-Deck key's, such as sym, mic, dollar or
// trackball_click. Pressing a chord presses its keys in order, and releasing
// it lets them go in the reverse.
KeymapTypingResult KeymapQueueTyping(
    const char* name, KeymapTypingAction action);

// Take the next queued typing event.
bool KeymapNextTyping(KeyboardEvent* event);

// Translate a T-Deck physical key event into a portable UIKeyEvent for menus.
// is_fn_held is whether $ is currently held (turning trackball up/down into
// Page Up/Down and trackball click into Esc), and is_sym_held is whether Sym
// is currently held (turning matrix keys into their printed symbol characters,
// including digits, '-' and '_', for text-entry screens).
UIKeyEvent KeymapToUIKey(
    KeyboardEvent event, bool is_fn_held, bool is_sym_held);

#endif  // YAX86_TDECK_KEYMAP_H
