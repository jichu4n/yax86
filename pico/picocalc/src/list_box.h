// PicoCalc wrapper over shared/ui/list_box.h: clears the status bar's problem
// message on any key press before forwarding to ListBoxHandleKey().
#ifndef YAX86_PICOCALC_LIST_BOX_H
#define YAX86_PICOCALC_LIST_BOX_H

#include "shared/ui/list_box.h"

// Whether event is a key press or repeat rather than a release. Also clears
// any problem message showing on the status bar.
bool ListBoxIsKeyPress(UIKeyEvent event);

// Handle a UIKeyEvent in a list box with num_items items: ignores releases,
// clears any status bar problem, and forwards event.key to ListBoxHandleKey().
ListBoxAction ListBoxHandleKeyEvent(
    ListBox* list_box, UIKeyEvent event, uint8_t num_items);

#endif  // YAX86_PICOCALC_LIST_BOX_H
