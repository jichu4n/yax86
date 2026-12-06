// One drive's configuration, from a VM's configuration: disabled, empty, a
// new blank image, or an existing image found in the browser, as the drive
// offers them.
#ifndef YAX86_PICOCALC_VM_DRIVE_CONFIG_SCREEN_H
#define YAX86_PICOCALC_VM_DRIVE_CONFIG_SCREEN_H

#include <stdbool.h>
#include <stdint.h>

#include "core/fdc.h"
#include "shared/fs/fs_fatfs.h"
#include "shared/ui/file_browser_fatfs.h"
#include "shared/ui/screen.h"

// What a VM's configuration has chosen for a drive, which can be a new
// blank image that vm.cfg could not yet name.
typedef struct VMDriveChoice {
  // The image in it, a path from the card's root, or empty for none.
  char path[kFSMaxPath + 1];
  // Size in bytes of a new blank image of its own instead, or 0 if not a new
  // blank image.
  uint32_t blank_size;
  // The drive's mechanism type, for a floppy drive.
  YFDCDriveType floppy_type;
  // Whether the drive is there: false for floppy disk 2 or a hard disk
  // disabled.
  bool is_present;
} VMDriveChoice;

// Show the choices for drive, one of the VM's, with what *chosen has, using
// browser if the user picks an existing image. A choice is written to *chosen
// before the screen goes back; an image is found in the browser first,
// starting in the folder of the one chosen, if one is. browser and chosen must
// outlive the screen.
ScreenResult VMDriveConfigScreenOpen(
    FileBrowser* browser, uint8_t drive, VMDriveChoice* chosen);

#endif  // YAX86_PICOCALC_VM_DRIVE_CONFIG_SCREEN_H
