// A floppy drive's page in the T-Deck in-VM menu: what the drive holds,
// "Choose disk image" / "Swap disk image" (opening the shared FatFs file
// browser), and "Eject" while the drive holds a disk.
#ifndef YAX86_TDECK_FLOPPY_DRIVE_SCREEN_H
#define YAX86_TDECK_FLOPPY_DRIVE_SCREEN_H

#include <stdbool.h>

#include "shared/disk/floppy_fatfs.h"
#include "shared/ui/screen.h"

typedef struct FloppyDriveScreenConfig {
  // Query the current image in a floppy drive, and whether FD1 holds the
  // built-in boot floppy.
  const DiskImage* (*floppy_image)(FloppyDrive drive);
  bool (*is_built_in_floppy)(void);
  // Insert or eject a floppy image in a drive.
  void (*insert_floppy)(FloppyDrive drive, const char* path);
  void (*eject_floppy)(FloppyDrive drive);
  // Ensure any startup card task has finished and return whether FatFs is
  // mounted.
  bool (*is_card_mounted)(void);
} FloppyDriveScreenConfig;

// Open drive's page in the in-VM menu. config and the callbacks inside it must
// outlive the open menu.
ScreenResult FloppyDriveScreenOpen(
    const FloppyDriveScreenConfig* config, FloppyDrive drive);

#endif  // YAX86_TDECK_FLOPPY_DRIVE_SCREEN_H
