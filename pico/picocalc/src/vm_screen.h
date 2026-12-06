// A VM's page, from Manage VMs: its memory size, its video adapter and the
// images in its drives, over what can be done to it: Configure, Rename, Clone
// and Delete.
#ifndef YAX86_PICOCALC_VM_SCREEN_H
#define YAX86_PICOCALC_VM_SCREEN_H

#include <stdint.h>

#include "shared/ui/screen.h"
#include "vm_manager.h"

// Show the page of the VM at index in vm_manager's list, reading its vm.cfg for
// its memory size, video adapter and drives. vm_manager must outlive the
// screen; once a screen under it has changed the card, the page goes back to
// Manage VMs.
ScreenResult VMScreenOpen(VMManager* vm_manager, uint8_t index);

#endif  // YAX86_PICOCALC_VM_SCREEN_H
