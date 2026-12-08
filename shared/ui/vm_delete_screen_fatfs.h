// Delete a VM: a confirmation screen naming what files in the VM's folder
// would be deleted with it and which other VMs use disks in its folder.
#ifndef YAX86_SHARED_UI_VM_DELETE_SCREEN_FATFS_H
#define YAX86_SHARED_UI_VM_DELETE_SCREEN_FATFS_H

#include <stdint.h>

#include "shared/ui/screen.h"
#include "shared/ui/vm_manager_fatfs.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// Ask whether to delete the VM at index in vm_manager's list, starting on
// Cancel. Confirming deletes it and notes the change in vm_manager before
// going back. vm_manager must outlive the screen.
ScreenResult VMDeleteScreenOpen(VMManager* vm_manager, uint8_t index);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_VM_DELETE_SCREEN_FATFS_H
