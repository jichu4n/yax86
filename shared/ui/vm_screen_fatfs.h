// A single VM's management page: summarizes its memory, video adapter, speed,
// and drives, and offers Configure, Rename, Clone, and Delete.
#ifndef YAX86_SHARED_UI_VM_SCREEN_FATFS_H
#define YAX86_SHARED_UI_VM_SCREEN_FATFS_H

#include <stdint.h>

#include "shared/ui/screen.h"
#include "shared/ui/vm_manager_fatfs.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// Show the summary and actions for the VM at index in vm_manager's list.
// vm_manager must outlive the screen.
ScreenResult VMScreenOpen(VMManager* vm_manager, uint8_t index);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_VM_SCREEN_FATFS_H
