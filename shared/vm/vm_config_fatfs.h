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
// and named values this firmware does not know are passed to on_ignored (if
// non-NULL) and skipped. Returns false, with the first problem described, if
// the file could not be read or has a malformed line or invalid strict setting;
// later valid lines are still read into config.
bool VMConfigFatFsRead(
    const VMEntry* vm, VMConfig* config, VMConfigOnIgnored on_ignored,
    void* ignored_context, char problem[kVMProblemLength + 1]);

// Write a VM's configuration to its file on a mounted FatFs volume, as
// VMConfigFatFsSaveDrive() writes one drive, making the file if there is none.
// Each drive is a path from the card's root, empty for none, or NULL for a
// drive not there, whose line is removed; each present floppy drive's type is
// written (as 360k, 720k, 1.2m or 1.44m, and removed when floppy disk 2 is not
// there); and video_adapter, memory_kb, and speed are always written. Returns
// false, with the problem described, if a path would be too long or the file
// could not be written.
bool VMConfigFatFsSave(
    const VMEntry* vm, const char* const drives[kNumVMDrives],
    const YFDCDriveType floppy_types[kNumVMFloppyDrives],
    const VMMachine* machine, char problem[kVMProblemLength + 1]);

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
