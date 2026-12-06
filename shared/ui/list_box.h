// A list box: a box over the guest's screen that lists items, one of them
// selected, such as a launcher's VMs, settings, or in-VM menu pages.
//
// This has what they have in common, apart from drawing the box itself, which
// is box.h's:
//
// - handling a key: moving the selection with the move keys, and telling the
//   screen whether Enter or Space selected the item, or Esc or Backspace went
//   back;
// - keeping the selected row of a long list in view, with arrows on the border
//   where there is more;
// - drawing the items, under lines of text if there are any.
//
// A list box's state is its screen's. These functions take it and the top row
// of a list as parameters, and keep nothing of their own.
#ifndef YAX86_SHARED_UI_LIST_BOX_H
#define YAX86_SHARED_UI_LIST_BOX_H

#include <stdbool.h>
#include <stdint.h>

#include "shared/ui/box.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  // The width of a box, in columns. Most boxes are narrow, centered on the
  // guest's screen. Wide pages such as status take the screen's whole width.
  kListBoxNarrowColumns = 40,
  kListBoxWideColumns = kBoxMaxColumns,
  // The rows of a list, which with its edges fill the most rows a box can
  // have. Page Up and Page Down move this far.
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
  // True for a key press or a held key's repeat; false for a release.
  bool is_pressed;
  // Printable ASCII character when key == kUIKeyChar, 0 otherwise.
  char character;
} UIKeyEvent;

// A list box's state.
typedef struct ListBox {
  // The index of the item selected.
  uint8_t selected;
  // Whether what is on the panel is out of date, so that the box is to be
  // drawn again. A key that moves the selection sets it. A screen points the
  // stack at it as its dirty flag, and the stack clears it once the screen has
  // drawn.
  bool is_dirty;
} ListBox;

// What a key did in a list box, which the screen acts on.
typedef enum ListBoxAction {
  // Nothing for the screen to do: a key released, or one a list box has no use
  // for.
  kListBoxActionNone = 0,
  // A move key, which moved the selection if there were items to move among. A
  // long list keeps the selected row in view.
  kListBoxActionMoved,
  // Enter or Space: the selected item is to be carried out.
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
// there are items to move among, which is when the box needs drawing again.
bool ListBoxMove(UIKey key, uint8_t num_items, uint8_t* selected);

// Handle a pressed UIKey in a list box with num_items items. A move key moves
// the selection, and Enter, Space, Esc and Backspace say what the screen is to
// do.
ListBoxAction ListBoxHandleKey(ListBox* list_box, UIKey key, uint8_t num_items);

// Handle a UIKeyEvent in a list box with num_items items. A release does
// nothing; a press or repeat is handled as ListBoxHandleKey() handles its key.
ListBoxAction ListBoxHandleKeyEvent(
    ListBox* list_box, UIKeyEvent event, uint8_t num_items);

// Keep row among a list's rows, with *top the row at the top of them.
void ListBoxScrollTo(uint8_t row, uint8_t* top);

// Draw up and down arrows on a list's border where it has more rows than it
// shows, above or below. The list has num_rows rows in all, and shows them
// from top.
void ListBoxDrawScrollArrows(Box* box, uint8_t top, uint8_t num_rows);

// Draw the items, num_items of them, under the lines of text, num_lines of
// them, if there are any, with the item at selected marked. If is_list_sized
// is set, the box is at least the size of a list, and has no blank row above
// the items when there are no lines: at power on there is no guest's screen to
// draw under a smaller box to hide the list's.
void ListBoxDrawItems(
    Box* box, const char* title, const char* const* lines, uint8_t num_lines,
    const BoxItem* items, uint8_t num_items, uint8_t selected,
    bool is_list_sized);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_LIST_BOX_H
