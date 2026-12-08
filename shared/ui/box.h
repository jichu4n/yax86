// A double-lined text box drawn over the guest's 80x25 text screen in CGA
// colors, with a centered title in its top edge and rows of text and
// selectable items inside.
#ifndef YAX86_SHARED_UI_BOX_H
#define YAX86_SHARED_UI_BOX_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  // Columns of a text row, matching the 80-column guest screen.
  kBoxMaxColumns = 80,
  // The most rows a box can have. The tallest non-list box - a 10-item in-VM
  // menu with padding and borders - sets the minimum at 14, and list-sized
  // launcher boxes (VM list, Manage VMs, file browser, Settings, etc.) take all
  // kBoxMaxRows (kListBoxRows + 2 = 12 list rows) by construction. A row is
  // 160 bytes of SRAM.
  kBoxMaxRows = 14,
  // The guest's text screen rows, which boxes center on.
  kBoxGuestRows = 25,

  // CGA attributes, a background color and a foreground color each. The
  // border is white on blue, text light gray on blue, the item selected
  // black on light gray, and the title yellow on blue.
  kBoxAttrBorder = 0x1F,
  kBoxAttrText = 0x17,
  kBoxAttrSelected = 0x70,
  kBoxAttrTitle = 0x1E,

  // Code page 437's up and down arrows, which mark more of a list above or
  // below what shows.
  kBoxArrowUp = 0x18,
  kBoxArrowDown = 0x19,
};

// A row of code page 437 characters and CGA attributes (foreground in the low
// nibble, background in the high).
typedef struct BoxTextRow {
  uint8_t chars[kBoxMaxColumns];
  uint8_t attrs[kBoxMaxColumns];
} BoxTextRow;

// A box of text drawn over the guest's screen.
typedef struct Box {
  // Its top left cell, in the panel's text cells.
  uint8_t column;
  uint8_t row;
  // Its size, in text cells.
  uint8_t columns;
  uint8_t rows;
  // Its rows, from the top. Only the first rows of them are drawn.
  BoxTextRow text[kBoxMaxRows];
} Box;

// An item in a box.
typedef struct BoxItem {
  // The item's text.
  const char* text;
  // Whether selecting it opens another box, which a chevron at its end says.
  bool opens_box;
} BoxItem;

// Fill a row of the box: its border, and its inside blank.
void BoxBlankRow(BoxTextRow* row, uint8_t columns);

// The top or bottom edge of the box, with a title centered in the top one.
void BoxEdgeRow(
    BoxTextRow* row, uint8_t columns, bool is_top, const char* title);

// A horizontal line across the box, separating groups of items.
void BoxSeparatorRow(BoxTextRow* row, uint8_t columns);

// Put text inside a row of the box from column, clipped at its border.
void BoxPutText(
    BoxTextRow* row, uint8_t columns, uint8_t column, const char* text,
    uint8_t attr);

// An item's row: its text, and the whole width inside the border marked if
// it is the item selected.
void BoxItemTextRow(
    BoxTextRow* row, uint8_t columns, const char* text, bool is_selected);

// An item's row, with a chevron near the right border if selecting it opens
// another box.
void BoxItemRow(
    BoxTextRow* row, uint8_t columns, const BoxItem* item, bool is_selected);

// Lay out a box of columns by rows, centered on the guest's 80x25 screen.
void BoxPlace(Box* box, uint8_t columns, uint8_t rows);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_BOX_H
