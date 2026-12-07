// A floppy drive's page in the in-VM menu: what the drive holds, and two
// items. "Choose disk image", or "Swap disk image" while the drive has a
// disk, opens the browser to find a floppy image on the card. "Eject", shown
// only while the drive has a disk, takes it out.
//
// An image selected in the browser goes in the drive, and the whole menu
// closes, so that the VM carries on with it. Eject leaves the page showing,
// with the first item selected. Both go through the board's callbacks, which
// say so on the status rows and save the drive to the VM's vm.cfg.
#ifndef YAX86_SHARED_UI_FLOPPY_DRIVE_SCREEN_FATFS_H
#define YAX86_SHARED_UI_FLOPPY_DRIVE_SCREEN_FATFS_H

#include "shared/disk/floppy_fatfs.h"
#include "shared/ui/screen.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

typedef struct FloppyDriveScreenConfig {
  // Passed to every callback below.
  void* context;
  // Query the current DiskImage state for a floppy drive.
  const DiskImage* (*floppy_image)(void* context, FloppyDrive drive);
  // Put the image at path, a path from the card's root, in drive.
  void (*insert_floppy)(void* context, FloppyDrive drive, const char* path);
  // Take the disk out of drive.
  void (*eject_floppy)(void* context, FloppyDrive drive);
  // Status-row key hint for the drive page, or NULL for kListBoxHint. Must
  // outlive the screen if non-NULL.
  const char* hint;
  // Status-row key hint for the file browser opened from this page, or NULL
  // for kBrowserScreenDefaultHint. Must outlive the screen if non-NULL.
  const char* browser_hint;
} FloppyDriveScreenConfig;

// Show drive's page, changing its disk through config's callbacks. config
// itself may live on the stack; its context and hint strings must outlive the
// screen. BrowserScreenSetStorage() must have been called first.
ScreenResult FloppyDriveScreenOpen(
    const FloppyDriveScreenConfig* config, FloppyDrive drive);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_FLOPPY_DRIVE_SCREEN_FATFS_H
