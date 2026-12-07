// PicoCalc wrapper over shared/vm/vm_config.h and shared/vm/vm_config_fatfs.h:
// adds the board's lazy SD mount and ignored-key logging when reading vm.cfg.
#ifndef YAX86_PICOCALC_VM_CONFIG_H
#define YAX86_PICOCALC_VM_CONFIG_H

#include <stdbool.h>

#include "shared/vm/vm_config.h"

// Read a VM's file, mounting the card first. Keys this firmware does not know
// are logged and skipped. Returns false, with the problem described in
// problem, if the file could not be read or has a line or value that is not
// understood; config then holds what was understood before it.
bool VMConfigRead(
    const VMEntry* vm, VMConfig* config, char problem[kVMProblemLength + 1]);

#endif  // YAX86_PICOCALC_VM_CONFIG_H
