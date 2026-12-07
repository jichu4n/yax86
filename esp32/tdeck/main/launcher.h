// Startup launcher mode on the T-Deck Plus: what runs on the startup task
// before the emulator task starts.
//
// When the SD card holds VMs under `yax86/vm`, LauncherRun() reads any start
// note left across esp_restart() by the in-VM menu's Reset or Power off, and
// either loads a VM immediately (after Reset, or when boot_delay=0) or opens
// the shared launcher menu (VM picker, auto-boot countdown, and Settings)
// until a VM is loaded. Without a mounted card or with no VMs yet, it returns
// false at once so the emulator boots the built-in MS-DOS 3.30 floppy.
#ifndef YAX86_TDECK_LAUNCHER_H
#define YAX86_TDECK_LAUNCHER_H

#include <stdbool.h>

#include "sdcard.h"
#include "settings.h"
#include "shared/vm/vm_config.h"
#include "shared/vm/vm_list_fatfs.h"

// What the start after an esp_restart() should do, left by the in-VM menu's
// Reset and Power off.
typedef enum StartIntent {
  // Start the VM again at once, without showing the launcher menu.
  kStartIntentRestart = 0,
  // Show the launcher menu with the VM selected and no countdown.
  kStartIntentMenu,
} StartIntent;

// Run launcher mode on the startup task (which owns FatFs before
// EmulatorStart()), returning true if a VM was loaded into *vm.
bool LauncherRun(
    const SdcardInfo* sd, VMList* vms, Settings* settings,
    bool were_settings_read, const char* settings_problem, VMConfig* vm);

// Restart the board via esp_restart(), leaving a start note in RTC NOINIT RAM
// for the next boot. name may be empty when restarting the built-in floppy.
void LauncherRestart(StartIntent intent, const char* name);

#endif  // YAX86_TDECK_LAUNCHER_H
