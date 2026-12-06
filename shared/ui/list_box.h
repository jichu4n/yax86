// A list box built on box.h: portable UI key events, selection movement with
// wrap-around and paging, scroll tracking with border arrows, and item-list
// layout.
#ifndef YAX86_SHARED_UI_LIST_BOX_H
#define YAX86_SHARED_UI_LIST_BOX_H

#include <stdbool.h>
#include <stdint.h>

#include "shared/ui/box.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  // Narrow centered box width and full-screen width, in columns.
  kListBoxNarrowColumns = 40,
  kListBoxWideColumns = kBoxMaxColumns,
  // Rows inside a full-height list box. Page Up and Page Down move this far.
  kListBoxRows = kBoxMaxRows - 2,
};

// Portable UI key codes translated from each board's physical keyboard.
typedef enum UIKey {
  kUIKeyNone = 0,
  kUIKeyUp,
  kUIKeyDown,
  kUIKeyLeft,
  kUIKeyRight,
  kUIKeyPageUp,
  kUIKeyPageDown,
  kUIKeyEnter,
  kUIKeySpace,
  kUIKeyEsc,
  kUIKeyBackspace,
  kUIKeyChar,
} UIKey;

typedef struct UIKeyEvent {
  UIKey key;
  // True for a key press or repeat; false for a release.
  bool is_pressed;
  // Printable ASCII character when key == kUIKeyChar, 0 otherwise.
  char character;
} UIKeyEvent;

// A list box's state, owned by its screen.
typedef struct ListBox {
  // The index of the item selected.
  uint8_t selected;
  // Whether what is on the panel is out of date, so that the box is to be
  // drawn again.
  bool is_dirty;
} ListBox;

// What a key did in a list box, which the screen acts on.
typedef enum ListBoxAction {
  // Nothing for the screen to do.
  kListBoxActionNone = 0,
  // A move key moved the selection (if there were items to move among).
  kListBoxActionMoved,
  // Enter or Space: carry out the selected item.
  kListBoxActionSelect,
  // Esc or Backspace: go back.
  kListBoxActionBack,
} ListBoxAction;

// The keys of most list boxes, for the status row.
extern const char kListBoxHint[];

// Whether key moves the selection: Up, Down, Page Up or Page Down.
bool ListBoxIsMoveKey(UIKey key);

// Move *selected for a move key, in a list with num_items items. Up and Down
// wrap around, and Page Up and Page Down stop at the ends. Returns whether
// there are items to move among.
bool ListBoxMove(UIKey key, uint8_t num_items, uint8_t* selected);

// Handle a pressed UIKey in a list box with num_items items.
ListBoxAction ListBoxHandleKey(ListBox* list_box, UIKey key, uint8_t num_items);

// Keep row among a list's kListBoxRows visible rows, with *top at the top.
void ListBoxScrollTo(uint8_t row, uint8_t* top);

// Draw up and down arrows on a list's right border where it has more rows than
// it shows, above or below.
void ListBoxDrawScrollArrows(Box* box, uint8_t top, uint8_t num_rows);

// Draw items[0..num_items) under lines[0..num_lines) (if any), with selected
// highlighted. If is_list_sized is true, the box is at least kListBoxRows + 2
// rows tall and has no blank row above the items when there are no lines.
void ListBoxDrawItems(
    Box* box, const char* title, const char* const* lines, uint8_t num_lines,
    const BoxItem* items, uint8_t num_items, uint8_t selected,
    bool is_list_sized);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_LIST_BOX_H
