// The T-Deck's in-VM menu, composed on shared/ui/ (ScreenStack, Box, ListBox):
// Speed selector (4.77MHz / Max), live Status page, Send Ctrl+Alt+Del, and
// Reset confirmation.
#ifndef YAX86_TDECK_MENU_H
#define YAX86_TDECK_MENU_H

#include <stdint.h>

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
