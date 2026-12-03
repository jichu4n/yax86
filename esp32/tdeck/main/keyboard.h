// The T-Deck's physical keys: the keyboard controller's 5x7 matrix, read in
// raw mode, and the trackball. Read on a task of their own on the first core,
// and queued as presses and releases for the emulator's task, which turns
// them into PC keys with keymap.c.
//
// The matrix has no diodes, so three keys held at three corners of a
// rectangle - two sharing a column and two a row - read the fourth as held
// too: Q, E and W read S as well. A press that completes a rectangle is held
// back until it no longer does, so two-key chords always come through and a
// ghost never does; three keys in an L do not, until one comes up.
#ifndef YAX86_TDECK_KEYBOARD_H
#define YAX86_TDECK_KEYBOARD_H

#include <stdbool.h>
#include <stdint.h>

enum {
  kKeyboardNumColumns = 5,
  kKeyboardNumRows = 7,
};

// A physical key: a matrix key, column * kKeyboardNumRows + row, as LilyGO's
// Keyboard_ESP32C3.ino lays them out, then the trackball.
typedef enum KeyboardKey {
  kKeyQ = 0, kKeyW, kKeySym, kKeyA, kKeyAlt, kKeySpace, kKeyMic,
  kKeyE, kKeyS, kKeyD, kKeyP, kKeyX, kKeyZ, kKeyLeftShift,
  kKeyR, kKeyG, kKeyT, kKeyRightShift, kKeyV, kKeyC, kKeyF,
  kKeyU, kKeyH, kKeyY, kKeyEnter, kKeyB, kKeyN, kKeyJ,
  kKeyO, kKeyL, kKeyI, kKeyBackspace, kKeyDollar, kKeyM, kKeyK,
  kKeyNumMatrixKeys,
  // A trackball direction is pressed and released for each step it rolls.
  kKeyTrackballUp = kKeyNumMatrixKeys,
  kKeyTrackballDown,
  kKeyTrackballLeft,
  kKeyTrackballRight,
  kKeyTrackballClick,
  kKeyNumKeys,
} KeyboardKey;

typedef struct KeyboardEvent {
  uint8_t key;
  bool is_pressed;
} KeyboardEvent;

typedef struct KeyboardStats {
  bool is_raw_mode;
  uint32_t num_scans;
  uint32_t num_read_errors;
  // Presses held back because they completed a rectangle.
  uint32_t num_ghost_holds;
  uint32_t num_events;
  uint32_t num_dropped;
  // The keyboard's backlight, 0 to 255, as last set.
  uint8_t backlight;
} KeyboardStats;

// Start reading on the first core. The board's power must already be on.
void KeyboardStart(void);

// Take the next event, without waiting. Called from one task only.
bool KeyboardNextEvent(KeyboardEvent* event);

// Set the keyboard's backlight, 0 for off to 255, from the keyboard's task,
// which owns the bus.
void KeyboardSetBacklight(uint8_t level);

KeyboardStats KeyboardGetStats(void);

// The key's name, for logs and the report.
const char* KeyboardKeyName(uint8_t key);

#endif  // YAX86_TDECK_KEYBOARD_H
