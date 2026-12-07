// The T-Deck's in-VM menu main page, composing the shared screen components in
// shared/ui/: Floppy disk 1/2 swapping, Speed chooser, Display brightness and
// Keyboard backlight choosers, live Status page, Send Ctrl+Alt+Del, Reset
// confirmation, and Power off (when running a VM).
#ifndef YAX86_TDECK_EMULATOR_MENU_SCREEN_H
#define YAX86_TDECK_EMULATOR_MENU_SCREEN_H

#include <stdbool.h>
#include <stdint.h>

#include "settings_screen.h"
#include "shared/ui/floppy_drive_screen_fatfs.h"
#include "shared/ui/screen.h"
#include "shared/ui/status_screen.h"
#include "shared/vm/vm_config.h"

// What closing the menu decided for the emulator loop to carry out.
typedef enum EmulatorMenuExit {
  kEmulatorMenuExitResume = 0,
  kEmulatorMenuExitCtrlAltDel,
  kEmulatorMenuExitReset,
  kEmulatorMenuExitPowerOff,
} EmulatorMenuExit;

typedef struct EmulatorMenuConfig {
  // Number of floppy drives attached to the VM (1 or 2), and callbacks for
  // FloppyDriveScreenOpen().
  uint8_t num_floppy_drives;
  // Whether Power off is shown (true when running a VM from the launcher).
  bool can_power_off;
  FloppyDriveScreenConfig floppy;
  // Authoritative speed mode and setter for applying changes immediately.
  const VMSpeed* speed;
  void (*set_speed)(VMSpeed speed);
  // Configuration for the Display brightness and Keyboard backlight choosers.
  SettingsScreenConfig settings;
  // Configuration for the shared Status screen.
  const StatusScreenConfig* status;
  // Written before the menu closes.
  EmulatorMenuExit* exit;
} EmulatorMenuConfig;

// Key legend shared across T-Deck submenu list boxes (Floppy, Speed, Reset).
extern const char kEmulatorMenuSubmenuHint[];

// Open the main in-VM menu screen. config and the pointers inside it must
// outlive the open menu.
ScreenResult EmulatorMenuScreenOpen(const EmulatorMenuConfig* config);

#endif  // YAX86_TDECK_EMULATOR_MENU_SCREEN_H
