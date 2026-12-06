#include "list_box.h"

#include "status_bar.h"

bool ListBoxIsKeyPress(UIKeyEvent event) {
  if (!event.is_pressed) {
    return false;
  }
  StatusBarClearProblem();
  return true;
}

ListBoxAction ListBoxHandleKeyEvent(
    ListBox* list_box, UIKeyEvent event, uint8_t num_items) {
  if (!ListBoxIsKeyPress(event)) {
    return kListBoxActionNone;
  }
  return ListBoxHandleKey(list_box, event.key, num_items);
}
