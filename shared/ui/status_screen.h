// The status page of an in-VM menu: a wide box of labeled lines on what the
// runtime found and what running the VM has cost so far, such as the clock,
// the boot and the speed. It is drawn again every second while it shows, so
// that its figures stay current. Any of Enter, Space, Esc and Backspace goes
// back.
//
// The line storage and formatting are the caller's. This only refreshes on a
// 1-second timer and draws them.
#ifndef YAX86_SHARED_UI_STATUS_SCREEN_H
#define YAX86_SHARED_UI_STATUS_SCREEN_H

#include <stdint.h>

#include "shared/ui/screen.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  // The lines on the page, and the longest value one can have.
  kStatusScreenNumLines = 7,
  kStatusScreenValueColumns = 68,
};

// One line of the status page.
typedef struct StatusScreenLine {
  // What the line is about, such as "Clock", drawn as a label at its start.
  const char* label;
  // The line's figures, as text.
  char value[kStatusScreenValueColumns + 1];
} StatusScreenLine;

// Callback invoked right before drawing to refresh lines.
typedef void (*StatusScreenDescribe)(
    StatusScreenLine lines[kStatusScreenNumLines]);

// Monotonic microsecond clock for the 1-second refresh cadence.
typedef uint64_t (*StatusScreenClock)(void);

typedef struct StatusScreenConfig {
  // Caller-owned buffer of kStatusScreenNumLines lines.
  StatusScreenLine* lines;
  // Optional callback called right before drawing to populate lines; NULL if
  // the caller keeps lines up to date externally.
  StatusScreenDescribe describe;
  // Monotonic microsecond clock for periodic refresh.
  StatusScreenClock now_us;
  // Key legend for the status row, or NULL for "Esc=Back".
  const char* hint;
} StatusScreenConfig;

// Show the status page using config. config and the pointers inside it must
// outlive the screen.
ScreenResult StatusScreenOpen(const StatusScreenConfig* config);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_STATUS_SCREEN_H
