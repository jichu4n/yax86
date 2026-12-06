// FatFs adapter for reading a VM's configuration (`yax86/vm/NAME/vm.cfg`) on
// an already-mounted FatFs volume.
#ifndef YAX86_SHARED_VM_VM_CONFIG_FATFS_H
#define YAX86_SHARED_VM_VM_CONFIG_FATFS_H

#include <stdbool.h>

#include "shared/vm/vm_config.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// Read vm's configuration file on a mounted FatFs volume into config. Keys
// this firmware does not know are passed to on_ignored_key (if non-NULL) and
// skipped. Returns false, with problem described, if the file could not be
// read or has a line or value that is not understood; config then holds what
// was understood before it.
bool VMConfigFatFsRead(
    const VMEntry* vm, VMConfig* config, VMConfigOnIgnoredKey on_ignored_key,
    void* ignored_context, char problem[kVMProblemLength + 1]);

// Save the image in a VM's drive, a path from the card's root or NULL or empty
// for none, to its `vm.cfg`, through ConfigFileFatFsUpdate(), written as
// FSRelativePath() makes it from the file's folder. Returns false, with the
// problem described, if the file could not be read, would be too long, or could
// not be written.
bool VMConfigFatFsSaveDrive(
    const VMConfig* config, uint8_t drive, const char* path,
    char problem[kVMProblemLength + 1]);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_VM_VM_CONFIG_FATFS_H
