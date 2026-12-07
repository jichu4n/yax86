// PicoCalc wrapper over shared/vm/vm_list_fatfs.h: adds the board's lazy SD
// mount before listing VMs in `yax86/vm`.
#ifndef YAX86_PICOCALC_VM_LIST_H
#define YAX86_PICOCALC_VM_LIST_H

#include "shared/vm/vm_list_fatfs.h"

// List the VMs in `yax86/vm`, mounting the card first, sorted by name. An
// empty list, with no card or no such folder, means there are none to choose
// from.
void VMListRead(VMList* list);

#endif  // YAX86_PICOCALC_VM_LIST_H
