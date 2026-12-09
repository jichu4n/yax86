// Board-configured status-row key legends for shared UI screens.
//
// Each board's physical keys differ (e.g. Enter/Esc/Backspace vs
// Click/Enter/Bksp/$+Click), while every screen's actions are the same. A
// board with non-default key names calls UIHintsSetKeyNames() once at startup
// with caller-owned storage (keeping the formatted strings out of internal
// DRAM on boards with PSRAM); boards using the Enter/Esc/Backspace defaults do
// not need to call it at all and pay zero RAM.
//
// Each UIHint value has its own distinct, stable pointer, so status bars may
// compare hint pointers directly to detect changes.
#ifndef YAX86_SHARED_UI_UI_HINTS_H
#define YAX86_SHARED_UI_UI_HINTS_H

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  // Maximum length of a formatted status-row hint string, excluding the
  // terminating NUL byte.
  kUIHintMaxLength = 64,
};

// Key names a board displays in status-row hints. Any NULL field falls back to
// the built-in default (Enter, Esc, Backspace, Enter/Esc).
typedef struct UIKeyNames {
  // Select or open the highlighted item in a list or menu (default "Enter").
  const char* select;
  // Confirm a text-entry screen (default "Enter").
  const char* confirm;
  // Return to the previous screen, or close a top-level menu (default "Esc").
  const char* back;
  // Cancel a browser or text-entry screen without applying (default "Esc").
  const char* cancel;
  // Erase the last typed character (default "Backspace").
  const char* erase;
  // Move up one directory in the file browser (default "Backspace").
  const char* up;
  // Dismiss an informational screen such as Status (default "Enter/Esc").
  const char* dismiss;
} UIKeyNames;

// Standard status-row hints used by shared and board screens.
typedef enum UIHint {
  kUIHintList = 0,
  kUIHintLauncher,
  kUIHintMenu,
  kUIHintBrowser,
  kUIHintDismiss,
  kUIHintForm,
  kUIHintFormName,
  kUIHintRename,
  kUIHintClone,
  kUIHintConfirm,
  kUIHintDisconnect,
  kNumUIHints,
} UIHint;

// Caller-owned formatted hint table filled by UIHintsSetKeyNames().
typedef struct UIHints {
  char text[kNumUIHints][kUIHintMaxLength + 1];
} UIHints;

// Format every UIHint from names into storage and make storage active. storage
// must outlive all screens. Pass NULL for names or storage to restore the
// built-in defaults (Enter/Esc/Backspace).
void UIHintsSetKeyNames(const UIKeyNames* names, UIHints* storage);

// Stable pointer to the active status-row hint string for hint.
const char* UIHintText(UIHint hint);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_UI_HINTS_H
