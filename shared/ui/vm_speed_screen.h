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

typedef struct VMSpeedScreenConfig {
  // Initial selection, and where the chosen speed is written on selection.
  // Must outlive the screen.
  VMSpeed* chosen;
  // Matches ListBoxDrawItems(): true at power on with no guest screen
  // underneath, false over the guest screen.
  bool is_list_sized;
  // Status-row key legend, or NULL for kListBoxHint. Must outlive the screen
  // if non-NULL.
  const char* hint;
} VMSpeedScreenConfig;

// Open the speed chooser configured by config (which may live on the stack;
// its pointed-to objects must outlive the screen). Reports page name
// "vm_speed".
ScreenResult VMSpeedScreenOpen(const VMSpeedScreenConfig* config);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_VM_SPEED_SCREEN_H
