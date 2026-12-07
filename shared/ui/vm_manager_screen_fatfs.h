// Manage VMs, from the launcher menu: lists every VM on the card followed by
// New VM, opening a VM's page or the new-VM configuration form.
#ifndef YAX86_SHARED_UI_VM_MANAGER_SCREEN_FATFS_H
#define YAX86_SHARED_UI_VM_MANAGER_SCREEN_FATFS_H

#include "shared/ui/screen.h"
#include "shared/ui/vm_manager_fatfs.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// Open the Manage VMs screen configured by config (which may live on the
// stack; its pointed-to objects must outlive the Manage VMs flow).
ScreenResult VMManagerScreenOpen(const VMManagerConfig* config);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_VM_MANAGER_SCREEN_FATFS_H
