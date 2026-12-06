// The machine, on a task of its own on the second core: a VM from the SD card
// (with its configured memory size, video adapter, speed mode, and floppy/hard
// disk images) or, without a VM, the built-in MS-DOS 3.30 floppy in drive A
// with 640KB RAM and CGA. Paced to real time a batch at a time; between
// batches it takes keys, runs debug commands and hands the display its frames
// and status row.
#ifndef YAX86_TDECK_EMULATOR_H
#define YAX86_TDECK_EMULATOR_H

#include "settings.h"
#include "shared/vm/vm_config.h"
#include "shared/vm/vm_list_fatfs.h"

// Open the VM's disk images on the startup task (before FatFs ownership hands
// off to the emulator task) and start the emulator's task. vm may be NULL to
// boot the built-in floppy. The console, display and keyboard must be up.
void EmulatorStart(
    const Settings* settings, const VMList* vms, const VMConfig* vm);

#endif  // YAX86_TDECK_EMULATOR_H
