// Rename or clone a VM: a screen asking for the new name.
#ifndef YAX86_SHARED_UI_VM_NAME_SCREEN_FATFS_H
#define YAX86_SHARED_UI_VM_NAME_SCREEN_FATFS_H

#include <stdbool.h>
#include <stdint.h>

#include "shared/ui/screen.h"
#include "shared/ui/vm_manager_fatfs.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// Ask for a new name for the VM at index in vm_manager's list, to rename it
// or, with is_cloning, to copy it as a new VM (prefilled with NAME_2). When
// carried out, notes the change in vm_manager before going back; a name that
// will not do shows why and the screen stays. vm_manager must outlive the
// screen.
ScreenResult VMNameScreenOpen(
    VMManager* vm_manager, uint8_t index, bool is_cloning);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_VM_NAME_SCREEN_FATFS_H
