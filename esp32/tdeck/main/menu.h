// The T-Deck's in-VM menu, composed on shared/ui/ (ScreenStack, Box, ListBox,
// FileBrowser): Floppy disk 1/2 swapping with a FatFs file browser, Speed
// selector (4.77MHz / Max), live Status page, Send Ctrl+Alt+Del, and Reset
// confirmation.
#ifndef YAX86_TDECK_MENU_H
#define YAX86_TDECK_MENU_H

#include <stdbool.h>
#include <stdint.h>

#include "shared/disk/floppy_fatfs.h"
#include "shared/ui/screen.h"
#include "shared/vm/vm_config.h"

enum {
  // Lines on the Status page and the widest value a line holds.
  kMenuNumStatusLines = 7,
  kMenuStatusValueColumns = 68,
};

typedef struct MenuStatusLine {
  const char* label;
  char value[kMenuStatusValueColumns + 1];
} MenuStatusLine;

// What closing the menu decided for the emulator loop to carry out.
typedef enum MenuExit {
  kMenuExitResume = 0,
  kMenuExitCtrlAltDel,
  kMenuExitReset,
} MenuExit;

typedef struct MenuConfig {
  // Number of floppy drives attached to the VM (1 or 2).
  uint8_t num_floppy_drives;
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
  // Authoritative speed mode and setter for applying changes immediately.
  const VMSpeed* speed;
  void (*set_speed)(VMSpeed speed);
  // Populate the Status page's lines when it draws.
  void (*describe_status)(MenuStatusLine lines[kMenuNumStatusLines]);
  // Monotonic microsecond clock for the Status page's 1-second refresh.
  uint64_t (*now_us)(void);
  // Written before the menu closes.
  MenuExit* exit;
} MenuConfig;

// Open the main in-VM menu screen. config and the pointers inside it must
// outlive the open menu.
ScreenResult MenuOpen(const MenuConfig* config);

#endif  // YAX86_TDECK_MENU_H
