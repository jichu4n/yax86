// Choose a VM's speed mode: 4.77MHz or Max. Used both from a VM configuration
// form (to set the VM's default in vm.cfg) and from an in-VM menu (to switch
// the running VM's speed mode).
#ifndef YAX86_SHARED_UI_VM_SPEED_SCREEN_H
#define YAX86_SHARED_UI_VM_SPEED_SCREEN_H

#include <stdbool.h>

#include "shared/ui/screen.h"
#include "shared/vm/vm_config.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// Open the speed chooser with *chosen selected. Selecting an item writes it
// back through chosen and returns to the caller. is_list_sized matches
// ListBoxDrawItems() (true at power on with no guest screen underneath, false
// over the guest screen). hint is the status-row key legend (NULL for
// kListBoxHint), and page_name is the report page name (NULL for "vm_speed").
// chosen, hint and page_name must outlive the screen.
ScreenResult VMSpeedScreenOpen(
    VMSpeed* chosen, bool is_list_sized, const char* hint,
    const char* page_name);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_VM_SPEED_SCREEN_H
