// A VM's configuration, as its vm.cfg holds it: for a new VM, from the VM
// manager's New VM, or for an existing one, from its page's Configure. A
// new VM's name, typed in place, the memory size, the video adapter, speed,
// and what each drive holds, each chosen on a page of its own, then Create or
// Save.
#ifndef YAX86_SHARED_UI_VM_CONFIG_SCREEN_FATFS_H
#define YAX86_SHARED_UI_VM_CONFIG_SCREEN_FATFS_H

#include <stdint.h>

#include "shared/ui/screen.h"
#include "shared/ui/vm_manager_fatfs.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// Configure a new VM: no name, 640K, CGA, 4.77MHz, floppy disk 1 empty, floppy
// disk 2 and hard disk 2 disabled, and a new disk image as hard disk 1. Create
// makes the VM and notes it in vm_manager before the screen goes back; a name
// or drives that will not do show why, and the form stays. vm_manager must
// outlive the screen.
ScreenResult VMConfigScreenOpenNew(VMManager* vm_manager);

// Configure the existing VM at index in vm_manager's list, starting from its
// memory size, video adapter, speed, and drives as its vm.cfg has them. Save
// writes the configuration chosen, as for Create.
ScreenResult VMConfigScreenOpenExisting(VMManager* vm_manager, uint8_t index);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_VM_CONFIG_SCREEN_FATFS_H
