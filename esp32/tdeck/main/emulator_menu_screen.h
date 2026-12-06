// The T-Deck's in-VM menu main page, composing the shared screen components in
// shared/ui/: Speed chooser, live Status page, Send Ctrl+Alt+Del, and Reset
// confirmation.
#ifndef YAX86_TDECK_EMULATOR_MENU_SCREEN_H
#define YAX86_TDECK_EMULATOR_MENU_SCREEN_H

#include "shared/ui/screen.h"
#include "shared/ui/status_screen.h"
#include "shared/vm/vm_config.h"

// What closing the menu decided for the emulator loop to carry out.
typedef enum EmulatorMenuExit {
  kEmulatorMenuExitResume = 0,
  kEmulatorMenuExitCtrlAltDel,
  kEmulatorMenuExitReset,
} EmulatorMenuExit;

typedef struct EmulatorMenuConfig {
  // Authoritative speed mode and setter for applying changes immediately.
  const VMSpeed* speed;
  void (*set_speed)(VMSpeed speed);
  // Configuration for the shared Status screen.
  const StatusScreenConfig* status;
  // Written before the menu closes.
  EmulatorMenuExit* exit;
} EmulatorMenuConfig;

// Key legend shared across T-Deck submenu list boxes (Speed, Reset, etc.).
extern const char kEmulatorMenuSubmenuHint[];

// Open the main in-VM menu screen. config and the pointers inside it must
// outlive the open menu.
ScreenResult EmulatorMenuScreenOpen(const EmulatorMenuConfig* config);

#endif  // YAX86_TDECK_EMULATOR_MENU_SCREEN_H
