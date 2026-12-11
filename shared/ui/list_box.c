#include "shared/ui/list_box.h"

#include <stddef.h>

bool ListBoxIsMoveKey(UIKey key) {
  return key == kUIKeyUp || key == kUIKeyDown || key == kUIKeyPageUp ||
         key == kUIKeyPageDown;
}

bool ListBoxMove(UIKey key, uint16_t num_items, uint16_t* selected) {
  if (num_items == 0) {
    return false;
  }
  switch (key) {
    case kUIKeyUp:
      *selected = (*selected == 0 || *selected >= num_items)
                      ? (uint16_t)(num_items - 1)
                      : (uint16_t)(*selected - 1);
      break;
    case kUIKeyDown:
      *selected =
          (uint32_t)*selected + 1 < num_items ? (uint16_t)(*selected + 1) : 0;
      break;
    case kUIKeyPageUp:
      *selected =
          *selected > kListBoxRows ? (uint16_t)(*selected - kListBoxRows) : 0;
      if (*selected >= num_items) {
        *selected = (uint16_t)(num_items - 1);
      }
      break;
    case kUIKeyPageDown:
      *selected = (uint32_t)*selected + kListBoxRows < num_items
                      ? (uint16_t)(*selected + kListBoxRows)
                      : (uint16_t)(num_items - 1);
      break;
    default:
      return false;
  }
  return true;
}

ListBoxAction ListBoxHandleKey(
    ListBox* list_box, UIKey key, uint16_t num_items) {
  if (ListBoxIsMoveKey(key)) {
    if (ListBoxMove(key, num_items, &list_box->selected)) {
      list_box->is_dirty = true;
    }
    return kListBoxActionMoved;
  }
  switch (key) {
    case kUIKeyEnter:
    case kUIKeySpace:
      return kListBoxActionSelect;
    case kUIKeyBackspace:
    case kUIKeyEsc:
      return kListBoxActionBack;
    default:
      return kListBoxActionNone;
  }
}

ListBoxAction ListBoxHandleKeyEvent(
    ListBox* list_box, UIKeyEvent event, uint16_t num_items) {
  if (!event.is_pressed) {
    return kListBoxActionNone;
  }
  return ListBoxHandleKey(list_box, event.key, num_items);
}

void ListBoxScrollTo(uint16_t row, uint16_t* top) {
  if (row < *top) {
    *top = row;
  } else if (row >= (uint32_t)*top + kListBoxRows) {
    *top = (uint16_t)(row - kListBoxRows + 1);
  }
}

void ListBoxDrawScrollArrows(Box* box, uint16_t top, uint16_t num_rows) {
  if (top > 0) {
    box->text[1].chars[box->columns - 1] = kBoxArrowUp;
  }
  if ((uint32_t)top + kListBoxRows < num_rows) {
    box->text[kListBoxRows].chars[box->columns - 1] = kBoxArrowDown;
  }
}

void ListBoxDrawItems(
    Box* box, const char* title, const char* const* lines, uint8_t num_lines,
    const BoxItem* items, uint8_t num_items, uint16_t selected,
    bool is_list_sized) {
  // The box holds kBoxMaxRows: lines past what fits are left out, rather than
  // drawn past its rows.
  if (num_items + 4 + num_lines + 1 > kBoxMaxRows) {
    num_lines = num_items + 5 < kBoxMaxRows
                    ? (uint8_t)(kBoxMaxRows - num_items - 5)
                    : 0;
  }
  const uint8_t text_rows = num_lines > 0 ? (uint8_t)(num_lines + 1) : 0;
  // The edges, a blank row either side of the items, and the lines with a
  // blank row under them - or at power on, the list's size, as there is no
  // guest's screen to draw under a smaller box to hide the list's.
  uint8_t rows = (uint8_t)(num_items + 4 + text_rows);
  if (is_list_sized && rows < kListBoxRows + 2) {
    rows = kListBoxRows + 2;
  }
  BoxPlace(box, kListBoxNarrowColumns, rows);
  uint8_t row = 0;
  BoxEdgeRow(&box->text[row++], box->columns, true, title);
  if (!is_list_sized || num_lines > 0) {
    BoxBlankRow(&box->text[row++], box->columns);
  }
  for (uint8_t i = 0; i < num_lines; ++i) {
    BoxBlankRow(&box->text[row], box->columns);
    BoxPutText(&box->text[row++], box->columns, 3, lines[i], kBoxAttrText);
  }
  if (num_lines > 0) {
    BoxBlankRow(&box->text[row++], box->columns);
  }
  // The row bound is only a backstop against writing past box->text[]; callers
  // must keep kBoxMaxRows large enough for their longest list so a selected
  // item is never dropped.
  for (uint8_t i = 0; i < num_items && row + 1 < box->rows; ++i) {
    BoxItemRow(&box->text[row++], box->columns, &items[i], i == selected);
  }
  while (row + 1 < box->rows) {
    BoxBlankRow(&box->text[row++], box->columns);
  }
  BoxEdgeRow(&box->text[row], box->columns, false, NULL);
}
