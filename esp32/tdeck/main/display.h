// The panel's picture, drawn on the display task, on the first core, while
// the emulator's task runs the machine on the second.
//
// The guest's screen is rendered from a copy, YVideoCopyForRender(), into a
// frame buffer in RAM, and the rows that changed are sent to the panel. Text
// is 320x225 in the 4x9 font; a graphics mode's 640x200 is drawn 320x200,
// two pixels across to one. The status row is the bottom nine rows.
//
// The panel cannot be read back, so a screenshot is the frame buffer: what
// was drawn, which a fault on the way to the panel would not show.
//
// Each thing handed over has a flag only the emulator's task sets, once it
// has filled the buffer in, and only the display's task clears, once it has
// drawn it, so neither ever waits for the other: the emulator's task finding
// it set leaves the buffer alone and tries again later.
#ifndef YAX86_TDECK_DISPLAY_H
#define YAX86_TDECK_DISPLAY_H

#include <stdbool.h>
#include <stdint.h>

#include "core/video.h"
#include "shared/fonts/font_4x9.h"
#include "shared/ui/box.h"

enum {
  kDisplayColumns = kBoxMaxColumns,
  kDisplayBoxMaxRows = kBoxMaxRows,
};

// A row of text in the font, in CGA colors: character and attribute bytes.
typedef BoxTextRow DisplayTextRow;

// A box of text drawn over the guest's screen.
typedef Box DisplayBox;

typedef struct DisplayStats {
  // Frames drawn and frames handed over while one was still being drawn.
  uint32_t num_frames_drawn;
  uint32_t num_frames_late;
  // Time rendering into the frame buffer and sending rows to the panel.
  uint64_t render_us;
  uint64_t send_us;
  uint64_t num_rows_sent;
  // How often the panel has been turned off for want of a key.
  uint32_t num_blanks;
} DisplayStats;

// Bring up the panel and start the display task on the first core.
void DisplayStart(Font4x9 font);

// Switch the 4x9 font used for the status row.
void DisplaySetFont(Font4x9 font);

// Hand over the guest's screen, if it changed and the last is drawn. Returns
// false, copying nothing, if the last is still being drawn.
bool DisplaySendFrame(YVideoState* video);

// The status row to fill in, or NULL if the last is still being drawn; then
// DisplayEndStatus() to hand it over.
DisplayTextRow* DisplayBeginStatus(void);
void DisplayEndStatus(void);

// The overlay box to fill in, or NULL if the last is still being drawn; then
// DisplayEndBox() to hand it over. Drawn over the guest's screen in the 4x9
// font; closing the menu marks the guest screen dirty so it draws back over it.
DisplayBox* DisplayBeginBox(void);
void DisplayEndBox(void);

// Clear the area above the status row to black on the display task, before any
// queued box is drawn. Used by the launcher when a box shrinks or before
// handing off to the emulator.
void DisplayClear(void);

// Turn the panel off - asleep, its backlight off - or on again. Nothing is
// handed over while it is off: the guest's screen keeps what changed in its
// live state, and the next frame draws it.
void DisplaySetPower(bool is_on);

// Set the backlight, 1 to kLcdMaxBacklight, from the display task, which owns
// the panel.
void DisplaySetBacklight(uint8_t level);

// Send the frame buffer as the reply to the screenshot command with this id,
// from the display task. Returns false if one is already being sent.
bool DisplaySendScreenshot(uint32_t id);

DisplayStats DisplayGetStats(void);

#endif  // YAX86_TDECK_DISPLAY_H
