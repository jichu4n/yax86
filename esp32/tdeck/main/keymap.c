#include "keymap.h"

#include <string.h>

enum {
  // Set 1 scancodes.
  kScanEsc = 0x01,
  kScanTab = 0x0F,
  kScanEnter = 0x1C,
  kScanCtrl = 0x1D,
  kScanLeftShift = 0x2A,
  kScanRightShift = 0x36,
  kScanAlt = 0x38,
  kScanSpace = 0x39,
  kScanCapsLock = 0x3A,
  kScanF1 = 0x3B,
  kScanF10 = 0x44,
  kScanNumLock = 0x45,
  kScanScrollLock = 0x46,
  kScanHome = 0x47,
  kScanUp = 0x48,
  kScanPageUp = 0x49,
  kScanLeft = 0x4B,
  kScanRight = 0x4D,
  kScanEnd = 0x4F,
  kScanDown = 0x50,
  kScanPageDown = 0x51,
  kScanInsert = 0x52,
  kScanDelete = 0x53,
  kScanBackspace = 0x0E,
  kScanBreakBit = 0x80,

  kRepeatDelayMs = 500,
  kRepeatIntervalMs = 100,

  kTypingQueueLength = 64,
  kMaxChordKeys = 3,
};

// A printable character's PC key: its scancode, and whether Shift types it.
typedef struct CharKey {
  uint8_t scancode;
  bool needs_shift;
} CharKey;

// ' ' to '~'.
static const CharKey kCharKeys[0x7F - 0x20] = {
    {0x39, 0}, {0x02, 1}, {0x28, 1}, {0x04, 1}, {0x05, 1}, {0x06, 1},
    {0x08, 1}, {0x28, 0}, {0x0A, 1}, {0x0B, 1}, {0x09, 1}, {0x0D, 1},
    {0x33, 0}, {0x0C, 0}, {0x34, 0}, {0x35, 0}, {0x0B, 0}, {0x02, 0},
    {0x03, 0}, {0x04, 0}, {0x05, 0}, {0x06, 0}, {0x07, 0}, {0x08, 0},
    {0x09, 0}, {0x0A, 0}, {0x27, 1}, {0x27, 0}, {0x33, 1}, {0x0D, 0},
    {0x34, 1}, {0x35, 1}, {0x03, 1}, {0x1E, 1}, {0x30, 1}, {0x2E, 1},
    {0x20, 1}, {0x12, 1}, {0x21, 1}, {0x22, 1}, {0x23, 1}, {0x17, 1},
    {0x24, 1}, {0x25, 1}, {0x26, 1}, {0x32, 1}, {0x31, 1}, {0x18, 1},
    {0x19, 1}, {0x10, 1}, {0x13, 1}, {0x1F, 1}, {0x14, 1}, {0x16, 1},
    {0x2F, 1}, {0x11, 1}, {0x2D, 1}, {0x15, 1}, {0x2C, 1}, {0x1A, 0},
    {0x2B, 0}, {0x1B, 0}, {0x07, 1}, {0x0C, 1}, {0x29, 0}, {0x1E, 0},
    {0x30, 0}, {0x2E, 0}, {0x20, 0}, {0x12, 0}, {0x21, 0}, {0x22, 0},
    {0x23, 0}, {0x17, 0}, {0x24, 0}, {0x25, 0}, {0x26, 0}, {0x32, 0},
    {0x31, 0}, {0x18, 0}, {0x19, 0}, {0x10, 0}, {0x13, 0}, {0x1F, 0},
    {0x14, 0}, {0x16, 0}, {0x2F, 0}, {0x11, 0}, {0x2D, 0}, {0x15, 0},
    {0x2C, 0}, {0x1A, 1}, {0x2B, 1}, {0x1B, 1}, {0x29, 1},
};

// What each matrix key types alone, as a PC key held while it is held, and
// with Sym, and with Sym and Shift, as characters. 0 for nothing.
typedef struct MatrixKey {
  uint8_t scancode;
  char sym;
  char sym_shift;
  // With Fn held: a PC key held while it is held, or 0.
  uint8_t fn_scancode;
} MatrixKey;

static const MatrixKey kMatrixKeys[kKeyNumMatrixKeys] = {
    [kKeyQ] = {0x10, '#', '~', 0},
    [kKeyW] = {0x11, '1', '`', kScanF1},
    [kKeySym] = {0, 0, 0, 0},
    [kKeyA] = {0x1E, '*', 0, kScanCapsLock},
    [kKeyAlt] = {kScanAlt, 0, 0, 0},
    [kKeySpace] = {kScanSpace, 0, 0, kScanTab},
    [kKeyMic] = {kScanCtrl, '0', 0, kScanF10},
    [kKeyE] = {0x12, '2', 0, kScanF1 + 1},
    [kKeyS] = {0x1F, '4', 0, kScanF1 + 3},
    [kKeyD] = {0x20, '5', '%', kScanF1 + 4},
    [kKeyP] = {0x19, '@', 0, 0},
    [kKeyX] = {0x2D, '8', 0, kScanF1 + 7},
    [kKeyZ] = {0x2C, '7', '&', kScanF1 + 6},
    [kKeyLeftShift] = {kScanLeftShift, 0, 0, 0},
    [kKeyR] = {0x13, '3', '{', kScanF1 + 2},
    [kKeyG] = {0x22, '/', '\\', 0},
    [kKeyT] = {0x14, '(', '[', 0},
    [kKeyRightShift] = {kScanRightShift, 0, 0, 0},
    [kKeyV] = {0x2F, '?', 0, 0},
    [kKeyC] = {0x2E, '9', 0, kScanF1 + 8},
    [kKeyF] = {0x21, '6', '^', kScanF1 + 5},
    [kKeyU] = {0x16, '_', '}', 0},
    [kKeyH] = {0x23, ':', '|', 0},
    [kKeyY] = {0x15, ')', ']', 0},
    [kKeyEnter] = {kScanEnter, 0, 0, 0},
    [kKeyB] = {0x30, '!', 0, 0},
    [kKeyN] = {0x31, ',', '<', kScanNumLock},
    [kKeyJ] = {0x24, ';', 0, 0},
    [kKeyO] = {0x18, '+', '=', 0},
    [kKeyL] = {0x26, '"', 0, kScanScrollLock},
    [kKeyI] = {0x17, '-', 0, 0},
    [kKeyBackspace] = {kScanBackspace, 0, 0, 0},
    [kKeyDollar] = {0, 0, 0, 0},
    [kKeyM] = {0x32, '.', '>', 0},
    [kKeyK] = {0x25, '\'', 0, 0},
};

static bool g_is_held[kKeyNumKeys];
// The PC key each physical key holds down, to let go on its release.
static uint8_t g_held_scancode[kKeyNumKeys];
// Whether a key was pressed while $ was held, which keeps it from typing $.
static bool g_was_fn_used;
// The held key's repeat. A key holding a PC key down repeats its make code;
// one that taps a PC key taps it again, with Shift worked out afresh each
// time, since the T-Deck's Shift may have come up since.
static uint8_t g_repeat_key = kKeyNumKeys;
static uint32_t g_repeat_due_ms;
// The PC key the last Tap() tapped, which a tapping key repeats.
static CharKey g_last_tap;

static void Emit(KeymapOutput* out, uint8_t scancode) {
  if (out->num_scancodes < kKeymapMaxScancodes) {
    out->scancodes[out->num_scancodes++] = scancode;
  }
}

static bool IsScancodeHeld(uint8_t scancode) {
  for (uint8_t key = 0; key < kKeyNumKeys; ++key) {
    if (g_held_scancode[key] == scancode) {
      return true;
    }
  }
  return false;
}

// A PC key pressed and released, with the PC's Shift as needs_shift says:
// pressed around it if it is not held, let go around it if it is.
static void Tap(KeymapOutput* out, uint8_t scancode, bool needs_shift) {
  g_last_tap = (CharKey){.scancode = scancode, .needs_shift = needs_shift};
  const bool is_left = IsScancodeHeld(kScanLeftShift);
  const bool is_right = IsScancodeHeld(kScanRightShift);
  if (needs_shift && !is_left && !is_right) {
    Emit(out, kScanLeftShift);
  } else if (!needs_shift) {
    if (is_left) {
      Emit(out, kScanLeftShift | kScanBreakBit);
    }
    if (is_right) {
      Emit(out, kScanRightShift | kScanBreakBit);
    }
  }
  Emit(out, scancode);
  Emit(out, scancode | kScanBreakBit);
  if (needs_shift && !is_left && !is_right) {
    Emit(out, kScanLeftShift | kScanBreakBit);
  } else if (!needs_shift) {
    if (is_left) {
      Emit(out, kScanLeftShift);
    }
    if (is_right) {
      Emit(out, kScanRightShift);
    }
  }
}

static void TapChar(KeymapOutput* out, char character) {
  const CharKey key = kCharKeys[character - ' '];
  Tap(out, key.scancode, key.needs_shift);
}

static void Hold(KeymapOutput* out, uint8_t key, uint8_t scancode) {
  g_held_scancode[key] = scancode;
  Emit(out, scancode);
}

static bool IsModifierScancode(uint8_t scancode) {
  return scancode == kScanLeftShift || scancode == kScanRightShift ||
         scancode == kScanCtrl || scancode == kScanAlt ||
         scancode == kScanCapsLock || scancode == kScanNumLock ||
         scancode == kScanScrollLock;
}

// What a press does, given the keys already held. Returns whether it repeats.
static bool Press(KeymapOutput* out, uint8_t key) {
  const bool is_sym = g_is_held[kKeySym];
  const bool is_fn = g_is_held[kKeyDollar];
  const bool is_shift =
      g_is_held[kKeyLeftShift] || g_is_held[kKeyRightShift];
  if (key == kKeyDollar) {
    g_was_fn_used = false;
    return false;
  }
  if (is_fn) {
    g_was_fn_used = true;
  }
  if (key == kKeySym) {
    return false;
  }
  switch (key) {
    case kKeyTrackballUp:
      Tap(out, is_fn ? kScanPageUp : kScanUp, false);
      return false;
    case kKeyTrackballDown:
      Tap(out, is_fn ? kScanPageDown : kScanDown, false);
      return false;
    case kKeyTrackballLeft:
      Tap(out, is_fn ? kScanHome : kScanLeft, false);
      return false;
    case kKeyTrackballRight:
      Tap(out, is_fn ? kScanEnd : kScanRight, false);
      return false;
    case kKeyTrackballClick:
      Hold(out, key, kScanEsc);
      return true;
  }
  const MatrixKey* matrix = &kMatrixKeys[key];
  if (is_fn) {
    switch (key) {
      case kKeyBackspace:
        Tap(out, kScanDelete, false);
        return true;
      case kKeyEnter:
        Tap(out, kScanInsert, false);
        return true;
      case kKeyB: {
        // Ctrl-Break: Ctrl and Scroll Lock, which a PC/XT names Break. A Ctrl
        // already held is left held.
        const bool is_ctrl = IsScancodeHeld(kScanCtrl);
        if (!is_ctrl) {
          Emit(out, kScanCtrl);
        }
        Emit(out, kScanScrollLock);
        Emit(out, kScanScrollLock | kScanBreakBit);
        if (!is_ctrl) {
          Emit(out, kScanCtrl | kScanBreakBit);
        }
        return false;
      }
    }
    if (matrix->fn_scancode != 0) {
      Hold(out, key, matrix->fn_scancode);
      return !IsModifierScancode(matrix->fn_scancode);
    }
    return false;
  }
  if (is_sym) {
    const char character = is_shift ? matrix->sym_shift : matrix->sym;
    if (character != 0) {
      TapChar(out, character);
      return true;
    }
    if (is_shift || matrix->scancode == 0 || key == kKeyMic) {
      return false;
    }
  }
  if (matrix->scancode == 0) {
    return false;
  }
  Hold(out, key, matrix->scancode);
  return !IsModifierScancode(matrix->scancode);
}

static void Release(KeymapOutput* out, uint8_t key) {
  if (g_held_scancode[key] != 0) {
    Emit(out, g_held_scancode[key] | kScanBreakBit);
    g_held_scancode[key] = 0;
  }
  if (key == kKeyDollar && !g_was_fn_used) {
    TapChar(out, '$');
  }
}

KeymapOutput KeymapHandleEvent(KeyboardEvent event, uint32_t now_ms) {
  KeymapOutput out = {0};
  // A trackball step is pressed and released at once and never held, so its
  // release, like a repeated press or release of any key, does nothing.
  if (event.key >= kKeyNumKeys || event.is_pressed == g_is_held[event.key]) {
    return out;
  }
  if (event.is_pressed) {
    const bool does_repeat = Press(&out, event.key);
    g_is_held[event.key] = event.key < kKeyTrackballUp ||
                           event.key == kKeyTrackballClick;
    if (does_repeat) {
      g_repeat_key = event.key;
      g_repeat_due_ms = now_ms + kRepeatDelayMs;
    } else if (g_repeat_key != kKeyNumKeys && out.num_scancodes > 0) {
      g_repeat_key = kKeyNumKeys;
    }
  } else {
    g_is_held[event.key] = false;
    Release(&out, event.key);
    if (event.key == g_repeat_key) {
      g_repeat_key = kKeyNumKeys;
    }
  }
  return out;
}

KeymapOutput KeymapTick(uint32_t now_ms) {
  KeymapOutput out = {0};
  if (g_repeat_key == kKeyNumKeys || (int32_t)(now_ms - g_repeat_due_ms) < 0) {
    return out;
  }
  g_repeat_due_ms += kRepeatIntervalMs;
  if ((int32_t)(now_ms - g_repeat_due_ms) >= 0) {
    g_repeat_due_ms = now_ms + kRepeatIntervalMs;
  }
  if (g_held_scancode[g_repeat_key] != 0) {
    Emit(&out, g_held_scancode[g_repeat_key]);
  } else {
    Tap(&out, g_last_tap.scancode, g_last_tap.needs_shift);
  }
  return out;
}

KeymapHeld KeymapGetHeld(void) {
  return (KeymapHeld){
      .is_sym = g_is_held[kKeySym],
      .is_fn = g_is_held[kKeyDollar],
      .is_ctrl = IsScancodeHeld(kScanCtrl),
      .is_alt = IsScancodeHeld(kScanAlt),
      .is_shift = IsScancodeHeld(kScanLeftShift) ||
                  IsScancodeHeld(kScanRightShift),
  };
}

// ============================================================================
// Typing
// ============================================================================

static KeyboardEvent g_typing[kTypingQueueLength];
static uint8_t g_typing_head;
static uint8_t g_typing_length;

typedef struct NamedChord {
  const char* name;
  uint8_t keys[kMaxChordKeys];
  uint8_t num_keys;
} NamedChord;

static const NamedChord kNamedChords[] = {
    {"shift", {kKeyLeftShift}, 1},
    {"rshift", {kKeyRightShift}, 1},
    {"ctrl", {kKeyMic}, 1},
    {"alt", {kKeyAlt}, 1},
    {"fn", {kKeyDollar}, 1},
    {"esc", {kKeyTrackballClick}, 1},
    {"up", {kKeyTrackballUp}, 1},
    {"down", {kKeyTrackballDown}, 1},
    {"left", {kKeyTrackballLeft}, 1},
    {"right", {kKeyTrackballRight}, 1},
    {"tab", {kKeyDollar, kKeySpace}, 2},
    {"delete", {kKeyDollar, kKeyBackspace}, 2},
    {"insert", {kKeyDollar, kKeyEnter}, 2},
    {"home", {kKeyDollar, kKeyTrackballLeft}, 2},
    {"end", {kKeyDollar, kKeyTrackballRight}, 2},
    {"pageup", {kKeyDollar, kKeyTrackballUp}, 2},
    {"pagedown", {kKeyDollar, kKeyTrackballDown}, 2},
    {"capslock", {kKeyDollar, kKeyA}, 2},
    {"numlock", {kKeyDollar, kKeyN}, 2},
    {"scrolllock", {kKeyDollar, kKeyL}, 2},
    {"break", {kKeyDollar, kKeyB}, 2},
    {"f1", {kKeyDollar, kKeyW}, 2},
    {"f2", {kKeyDollar, kKeyE}, 2},
    {"f3", {kKeyDollar, kKeyR}, 2},
    {"f4", {kKeyDollar, kKeyS}, 2},
    {"f5", {kKeyDollar, kKeyD}, 2},
    {"f6", {kKeyDollar, kKeyF}, 2},
    {"f7", {kKeyDollar, kKeyZ}, 2},
    {"f8", {kKeyDollar, kKeyX}, 2},
    {"f9", {kKeyDollar, kKeyC}, 2},
    {"f10", {kKeyDollar, kKeyMic}, 2},
};

// The keys that type a single printable character.
static bool FindCharChord(char character, NamedChord* chord) {
  chord->num_keys = 0;
  if (character == '$') {
    chord->keys[chord->num_keys++] = kKeyDollar;
    return true;
  }
  if (character == ' ') {
    chord->keys[chord->num_keys++] = kKeySpace;
    return true;
  }
  const bool is_upper = character >= 'A' && character <= 'Z';
  const char lower = is_upper ? (char)(character - 'A' + 'a') : character;
  for (uint8_t key = 0; key < kKeyNumMatrixKeys; ++key) {
    const char* name = KeyboardKeyName(key);
    if (lower >= 'a' && lower <= 'z' && name[0] == lower && name[1] == '\0') {
      if (is_upper) {
        chord->keys[chord->num_keys++] = kKeyLeftShift;
      }
      chord->keys[chord->num_keys++] = key;
      return true;
    }
    if (kMatrixKeys[key].sym == character) {
      chord->keys[chord->num_keys++] = kKeySym;
      chord->keys[chord->num_keys++] = key;
      return true;
    }
    if (kMatrixKeys[key].sym_shift == character) {
      chord->keys[chord->num_keys++] = kKeySym;
      chord->keys[chord->num_keys++] = kKeyLeftShift;
      chord->keys[chord->num_keys++] = key;
      return true;
    }
  }
  return false;
}

static bool FindChord(const char* name, NamedChord* chord) {
  for (size_t i = 0; i < sizeof(kNamedChords) / sizeof(kNamedChords[0]); ++i) {
    if (strcmp(name, kNamedChords[i].name) == 0) {
      *chord = kNamedChords[i];
      return true;
    }
  }
  if (name[0] >= ' ' && name[0] <= '~' && name[1] == '\0') {
    return FindCharChord(name[0], chord);
  }
  for (uint8_t key = 0; key < kKeyNumKeys; ++key) {
    if (strcmp(name, KeyboardKeyName(key)) == 0) {
      chord->keys[0] = key;
      chord->num_keys = 1;
      return true;
    }
  }
  return false;
}

static void QueueTyping(uint8_t key, bool is_pressed) {
  g_typing[(g_typing_head + g_typing_length) % kTypingQueueLength] =
      (KeyboardEvent){.key = key, .is_pressed = is_pressed};
  ++g_typing_length;
}

KeymapTypingResult KeymapQueueTyping(
    const char* name, KeymapTypingAction action) {
  NamedChord chord;
  if (!FindChord(name, &chord)) {
    return kKeymapUnknownKey;
  }
  const uint8_t num_events =
      (uint8_t)(chord.num_keys * (action == kKeymapTap ? 2 : 1));
  if (g_typing_length + num_events > kTypingQueueLength) {
    return kKeymapQueueFull;
  }
  if (action != kKeymapRelease) {
    for (uint8_t i = 0; i < chord.num_keys; ++i) {
      QueueTyping(chord.keys[i], true);
    }
  }
  if (action != kKeymapPress) {
    for (uint8_t i = chord.num_keys; i > 0; --i) {
      QueueTyping(chord.keys[i - 1], false);
    }
  }
  return kKeymapQueued;
}

bool KeymapNextTyping(KeyboardEvent* event) {
  if (g_typing_length == 0) {
    return false;
  }
  *event = g_typing[g_typing_head];
  g_typing_head = (uint8_t)((g_typing_head + 1) % kTypingQueueLength);
  --g_typing_length;
  return true;
}

UIKeyEvent KeymapToUIKey(
    KeyboardEvent event, bool is_fn_held, bool is_sym_held) {
  UIKeyEvent ui = {
      .key = kUIKeyNone,
      .is_pressed = event.is_pressed,
      .character = '\0',
  };
  switch (event.key) {
    case kKeyTrackballUp:
      ui.key = is_fn_held ? kUIKeyPageUp : kUIKeyUp;
      break;
    case kKeyTrackballDown:
      ui.key = is_fn_held ? kUIKeyPageDown : kUIKeyDown;
      break;
    case kKeyTrackballLeft:
      ui.key = kUIKeyLeft;
      break;
    case kKeyTrackballRight:
      ui.key = kUIKeyRight;
      break;
    case kKeyTrackballClick:
      ui.key = is_fn_held ? kUIKeyEsc : kUIKeyEnter;
      break;
    case kKeyEnter:
      ui.key = kUIKeyEnter;
      break;
    case kKeySpace:
      ui.key = kUIKeySpace;
      break;
    case kKeyBackspace:
      ui.key = kUIKeyBackspace;
      break;
    default:
      if (event.key < kKeyNumMatrixKeys) {
        if (is_sym_held) {
          if (kMatrixKeys[event.key].sym != 0) {
            ui.key = kUIKeyChar;
            ui.character = kMatrixKeys[event.key].sym;
          }
        } else if (!is_fn_held) {
          const char* name = KeyboardKeyName(event.key);
          if (name[0] >= 'a' && name[0] <= 'z' && name[1] == '\0') {
            ui.key = kUIKeyChar;
            ui.character = name[0];
          }
        }
      }
      break;
  }
  return ui;
}
