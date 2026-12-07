// Shared launcher menu screen: the first screen at power on, listing the VMs
// on the card followed by board-supplied action rows (such as Manage VMs, USB
// mass storage, and Settings), with an optional auto-boot countdown to the
// selected VM.
//
// Up and Down move the selection, Enter or Space starts the selected VM or
// opens the selected action's screen, and Esc / Backspace do nothing as there
// is no screen underneath. Any key stops the countdown.
//
// The launcher menu only decides what to do. It closes when a VM is to start,
// by a key or the countdown, or when an action screen's should_close_on_resume
// callback asks to close it (for example, after USB mass storage has given the
// card to the host); why is written to a LauncherMenuExit. Starting the VM,
// and acting on a closed action, are the board launcher's responsibility.
#ifndef YAX86_SHARED_UI_LAUNCHER_MENU_SCREEN_H
#define YAX86_SHARED_UI_LAUNCHER_MENU_SCREEN_H

#include <stdbool.h>
#include <stdint.h>

#include "shared/ui/screen.h"
#include "shared/vm/vm_list_fatfs.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// An action row shown below the VMs on the launcher menu, opening a screen of
// its own.
typedef struct LauncherMenuAction {
  const char* label;
  ScreenResult (*on_select)(void* context);
} LauncherMenuAction;

// Why the launcher menu closed.
typedef enum LauncherMenuExitReason {
  // Start the selected VM: Enter or Space was pressed on it, or the countdown
  // ran out.
  kLauncherMenuExitStartVM = 0,
  // An action screen's should_close_on_resume callback closed the menu (for
  // example, to re-read the card after USB mass storage).
  kLauncherMenuExitAction,
} LauncherMenuExitReason;

// Why the launcher menu closed, and which VM or action triggered it.
typedef struct LauncherMenuExit {
  LauncherMenuExitReason reason;
  // For kLauncherMenuExitStartVM, the VM's index in the VM list.
  uint8_t vm;
  // For kLauncherMenuExitAction, the action's index in actions[].
  uint8_t action;
} LauncherMenuExit;

typedef struct LauncherMenuScreenConfig {
  // The VMs on the card; must outlive the open menu (action screens such as
  // Manage VMs may modify it before returning).
  const VMList* vms;
  // Board-supplied action rows shown below the VMs (after a separator line
  // when there are VMs). Must outlive the open menu.
  const LauncherMenuAction* actions;
  uint8_t num_actions;
  // Passed to every action's on_select and to on_action_resume.
  void* context;
  // Optional callback run when returning from an action screen. Return true to
  // close the launcher menu with kLauncherMenuExitAction, or false to stay on
  // the launcher menu with that action selected.
  bool (*should_close_on_resume)(void* context, uint8_t action_index);
  // Index of the initially selected VM (or action when num_vms == 0).
  uint8_t selected;
  // How long to wait for a key before starting the selected VM by itself, or
  // 0 for no countdown. Ignored when vms->num_vms == 0 or now_us == NULL.
  uint32_t countdown_ms;
  // Monotonic clock in microseconds, for the auto-boot countdown.
  uint64_t (*now_us)(void);
  // Key legend for the status row, or NULL for "\x18\x19=Move  Enter=Select".
  const char* hint;
  // Written when the menu closes. Must outlive the open menu.
  LauncherMenuExit* exit;
} LauncherMenuScreenConfig;

// Open the launcher menu screen.
ScreenResult LauncherMenuScreenOpen(const LauncherMenuScreenConfig* config);

// Whether the launcher menu is open and still counting down to starting the
// selected VM by itself.
bool LauncherMenuScreenIsCounting(void);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_LAUNCHER_MENU_SCREEN_H
