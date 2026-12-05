// PicoCalc wrapper over shared/vm/vm_config.h and shared/vm/vm_config_fatfs.h:
// adds the board's lazy SD mount, ignored-key logging, menu labels, and
// writing/updating vm.cfg.
#ifndef YAX86_PICOCALC_VM_CONFIG_H
#define YAX86_PICOCALC_VM_CONFIG_H

#include <stdbool.h>
#include <stdint.h>

#include "config_file.h"
#include "shared/vm/vm_config.h"

// Each drive's full name - Floppy disk 1 ... Hard disk 2 - for the menus.
extern const char* const kVMDriveNames[kNumVMDrives];

// A VM's machine settings, outside its drives: video adapter, conventional
// memory in KB, and speed mode.
typedef struct VMMachine {
  YVideoAdapter video_adapter;
  uint16_t memory_kb;
  VMSpeed speed;
} VMMachine;

// A floppy drive type's label in the menu and on the status page (360KB,
// 720KB, 1.2MB, 1.44MB).
const char* VMConfigFloppyDriveTypeLabel(YFDCDriveType type);

// The speed mode's label in the menu and on the status page (4.77MHz, Max).
const char* VMConfigSpeedLabel(VMSpeed speed);

// Read a VM's file, mounting the card first. Keys this firmware does not know
// are logged and skipped. Returns false, with the problem described in
// problem, if the file could not be read or has a line or value that is not
// understood; config then holds what was understood before it.
bool VMConfigRead(
    const VMEntry* vm, VMConfig* config, char problem[kVMProblemLength + 1]);

// Write a VM's configuration to its file, as VMConfigSaveDrive() writes one
// drive, making the file if there is none. Each drive is a path from the
// card's root, empty for none, or NULL for a drive not there, whose line is
// removed; each present floppy drive's type is written (as 360k, 720k, 1.2m or
// 1.44m, and removed when floppy disk 2 is not there); and video_adapter, as
// cga or mda, and memory_kb are always written. Returns false, with the
// problem described, if a path would be too long or the file could not be
// written.
bool VMConfigSave(
    const VMEntry* vm, const char* const drives[kNumVMDrives],
    const YFDCDriveType floppy_types[kNumVMFloppyDrives],
    const VMMachine* machine, char problem[kVMProblemLength + 1]);

// Save the image in a VM's drive, a path from the card's root or NULL or
// empty for none, to its `vm.cfg`, through ConfigFileUpdate(), written as
// FSRelativePath() makes it from the file's folder. Returns false, with
// the problem described, if the file could not be read, would be too long, or
// could not be written.
bool VMConfigSaveDrive(
    const VMConfig* config, uint8_t drive, const char* path,
    char problem[kVMProblemLength + 1]);

#endif  // YAX86_PICOCALC_VM_CONFIG_H
