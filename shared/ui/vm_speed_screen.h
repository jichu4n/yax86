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

// Show the speed modes, with *chosen selected. Choosing one writes it to
// *chosen (and sets *did_choose to true if non-NULL; cleared to false on open)
// before the screen goes back. is_list_sized matches ListBoxDrawItems(): true
// at power on with no guest screen underneath, false over the guest screen.
// chosen and did_choose must outlive the screen. Reports page name "vm_speed".
ScreenResult VMSpeedScreenOpen(
    VMSpeed* chosen, bool is_list_sized, bool* did_choose);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_VM_SPEED_SCREEN_H
