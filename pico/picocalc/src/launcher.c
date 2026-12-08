#include "launcher.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "debug_command.h"
#include "disk_image.h"
#include "display.h"
#include "display_power.h"
#include "hardware/watchdog.h"
#include "keymap.h"
#include "launcher_status_bar.h"
#include "pico/stdlib.h"
#include "runtime_log.h"
#include "sdcard.h"
#include "settings_screen.h"
#include "shared/fonts/font_4x10.h"
#include "shared/ui/launcher_menu_screen.h"
#include "shared/ui/screen.h"
#include "shared/ui/usb_storage_screen.h"
#include "shared/ui/vm_manager_screen.h"
#include "shared/vm/vm_list.h"
#include "southbridge.h"
#include "status_bar.h"
#include "text.h"
#include "typing.h"
#include "usb_storage.h"
#include "yax86_pico.h"

enum {
  // The part of the guest's RAM a clone's files are copied through, before a
  // VM starts and the RAM is the guest's: 64 of the card's blocks, which go to
  // and from it a run at a time.
  kCopyBufferSize = 32 * 1024,
  // Written to g_start_note's marker by a reset or a power off, for the
  // start after the reboot - see LeaveStartNote().
  kStartNoteMarker = 0x5747A27E,

  // How often the status rows are composed again, and how long the loop
  // sleeps between passes, as the VM's loop does while its menu is open.
  kStatusUpdateMs = 100,
  kPollMs = 10,

  // How long a boot_default that could not be saved shows, as long as a
  // message would, and how often the rows are updated meanwhile.
  kProblemShownMs = 4000,
  kProblemPollMs = 100,

  kMillisecondsPerSecond = 1000,
};

typedef struct StartNote {
  // kStartNoteMarker while the note is to be acted on.
  uint32_t marker;
  StartIntent intent;
  // The VM's name.
  char name[kVMNameLength + 1];
} StartNote;

// Deliberately not zeroed at startup, so that it survives the reboot - see
// LeaveStartNote().
static StartNote __uninitialized_ram(g_start_note);

// Restart the board, leaving a note for the start after it, which takes it
// - see TakeStartNote(). Every start, whether from power on, a reset or a power
// off, begins from the same state. Nothing is lost: the keyboard controller
// keeps its power, and the guest's disks have every sector it wrote on the
// card.
//
// The note is in RAM that startup does not clear, as g_overclock_marker is: it
// survives the reboot but not a power cycle. It is only ever set across the
// reboot, and the start after takes it whatever it does next, so a later
// reboot - picotool's, or the power button's - never finds one left from
// before.
void LauncherLeaveStartNote(StartIntent intent, const char* name) {
  InitPrepareForReboot();
  g_start_note.intent = intent;
  memcpy(g_start_note.name, name, sizeof(g_start_note.name));
  g_start_note.marker = kStartNoteMarker;
  watchdog_reboot(0, 0, 0);
  for (;;) {
    tight_loop_contents();
  }
}

// Take the note a reset or power off left, if one did: returns whether there
// was one.
static bool TakeStartNote(StartNote* note) {
  if (g_start_note.marker != kStartNoteMarker) {
    return false;
  }
  g_start_note.marker = 0;
  note->intent = g_start_note.intent;
  // The name may have been left unterminated by RAM it never wrote.
  g_start_note.name[kVMNameLength] = '\0';
  memcpy(note->name, g_start_note.name, sizeof(note->name));
  return true;
}

// main.c's, which LauncherRun() is given: init status, VMs and settings.
static const InitStatus* g_init_status;
static VMList* g_vms;
static Settings* g_settings;
// Why the launcher menu closed.
static LauncherMenuExit g_exit;

// Read the card's settings, use their font, and set *default_vm to the
// index of the default VM in g_vms, or 0 without one. Returns false, with the
// problem shown on the launcher menu, if the settings had one. Kept out of
// line, so that its message is on core 0's stack only while it runs rather
// than in the frames of the callers it would be inlined into.
static __noinline bool ReadSettings(uint8_t* default_vm) {
  char problem[kVMProblemLength + 1];
  bool was_read = SettingsRead(g_settings, problem);
  DisplayPowerApplySettings(g_settings);
  DisplaySetFont(g_settings->font);
  *default_vm = 0;
  if (g_settings->boot_default[0] != '\0') {
    // Past the list's end, the first is the default instead.
    const uint8_t index = VMListFind(g_vms, g_settings->boot_default);
    if (index < kVMListMaxVMs) {
      *default_vm = index;
    }
  }
  if (!was_read) {
    char message[kTextColumns + 1];
    snprintf(message, sizeof(message), "YAX86.CFG: %s", problem);
    StatusBarSetProblem(message);
  }
  return was_read;
}

// Make the VM named name the one to start at the next power on, if it is not
// already. Writing the card only when it changes keeps a board that starts
// its default every time from writing at all.
static void SaveBootDefault(const char* name) {
  if (strcasecmp(g_settings->boot_default, name) == 0) {
    return;
  }
  char problem[kVMProblemLength + 1];
  if (SettingsSaveBootDefault(g_settings, name, problem)) {
    SYSTEM_INFO("boot_default_saved", Y_LOG_STRING("name", name));
    return;
  }
  char message[kTextColumns + 1];
  snprintf(
      message, sizeof(message), "Could not save boot_default: %.50s", problem);
  SYSTEM_WARN("boot_default_not_saved", Y_LOG_STRING("problem", problem));
  // Shown on the launcher's rows, for as long as a message is, before the
  // VM starts.
  StatusBarSetProblem(message);
  const absolute_time_t until = make_timeout_time_ms(kProblemShownMs);
  while (!time_reached(until)) {
    LauncherStatusBarUpdate(NULL);
    sleep_ms(kProblemPollMs);
  }
  StatusBarClearProblem();
}

static __noinline void LogIgnoredVM(
    const char* path, const char* key, const char* value,
    Y_UNUSED void* context) {
  if (value == NULL) {
    SYSTEM_WARN(
        "vm_config_key_ignored", Y_LOG_STRING("path", path),
        Y_LOG_STRING("key", key));
  } else {
    SYSTEM_WARN(
        "vm_config_value_ignored", Y_LOG_STRING("path", path),
        Y_LOG_STRING("key", key), Y_LOG_STRING("value", value));
  }
}

static bool ReadVMConfig(
    const VMEntry* vm, VMConfig* config, char problem[kVMProblemLength + 1]) {
  if (DiskImageMountCard() != kDiskImageOpen) {
    VMConfigInit(vm, config);
    snprintf(problem, kVMProblemLength + 1, "no SD card to read");
    return false;
  }
  return VMConfigRead(vm, config, LogIgnoredVM, NULL, problem);
}

// Load the VM at index in g_vms to start it: read its vm.cfg into *config,
// and make it the default. Returns false, with its problem shown on the
// launcher menu, if it does not read.
static __noinline bool LoadSelectedVM(uint8_t index, VMConfig* config) {
  const VMEntry* vm = &g_vms->vms[index];
  char problem[kVMProblemLength + 1];
  if (ReadVMConfig(vm, config, problem)) {
    SYSTEM_INFO(
        "vm_loaded", Y_LOG_STRING("path", vm->path),
        Y_LOG_STRING(
            "video_adapter", VMConfigVideoAdapterName(config->video_adapter)),
        Y_LOG_UINT("memory_kb", config->memory_kb),
        Y_LOG_STRING("speed", VMConfigSpeedName(config->speed)));
    SaveBootDefault(vm->name);
    return true;
  }
  char message[kTextColumns + 1];
  snprintf(message, sizeof(message), "%s: %s", vm->name, problem);
  StatusBarSetProblem(message);
  SYSTEM_WARN(
      "vm_config_problem", Y_LOG_STRING("path", vm->path),
      Y_LOG_STRING("problem", problem));
  return false;
}

static ScreenStack g_screen_stack;
// Set by USB mass storage once it has given the card or an image to the host,
// after which the card is read again.
static bool g_did_export;

static void ReadVMList(VMList* list) {
  list->num_vms = 0;
  list->is_truncated = false;
  if (DiskImageMountCard() != kDiskImageOpen) {
    return;
  }
  VMListRead(list);
}

static void RefreshVMs(VMList* vms, Y_UNUSED void* context) { ReadVMList(vms); }

static bool SaveVMManagerBootDefault(
    const char* name, Y_UNUSED void* context,
    char problem[kVMProblemLength + 1]) {
  return SettingsSaveBootDefault(g_settings, name, problem);
}

static void SetVMManagerProblem(const char* problem, Y_UNUSED void* context) {
  StatusBarSetProblem(problem);
}

static void DrawVMManagerProgress(
    const char* title, const char* what, uint64_t done, uint64_t total,
    Y_UNUSED void* context) {
  InitClockTrialTick();
  LauncherStatusBarUpdate("");
  DisplayBox* box = DisplayBeginBox();
  if (box == NULL) {
    return;
  }
  VMManagerFormatProgressBox(box, title, what, done, total);
  DisplayEndBox();
}

static ScreenResult OpenVMManager(void* context) {
  const VMManagerConfig config = {
      .vms = g_vms,
      .copy_buffer = (uint8_t*)context,
      .copy_buffer_size = kCopyBufferSize,
      .direct_memory_limit_bytes = kPicoGuestSRAMSize,
      .refresh_vms = RefreshVMs,
      .boot_default = g_settings->boot_default,
      .save_boot_default = SaveVMManagerBootDefault,
      .now_us = time_us_64,
      .set_problem = SetVMManagerProblem,
      .draw_progress = DrawVMManagerProgress,
      .logger = &g_runtime_logger,
      .log_module = &kSystemLogModule,
  };
  return VMManagerScreenOpen(&config);
}

static USBStorageScreenState g_usb_storage_state;

static void UnmountCardForUSB(Y_UNUSED void* context) {
  DiskImageUnmountCard();
}

static uint32_t CardNumBlocksForUSB(Y_UNUSED void* context) {
  return SdcardGetNumBlocks();
}

static bool ExportCardForUSB(Y_UNUSED void* context) {
  UsbStorageExportCard();
  return true;
}

static bool ExportImageForUSB(DiskImage* image, Y_UNUSED void* context) {
  UsbStorageExportImage(image);
  return true;
}

static void StopExportingForUSB(Y_UNUSED void* context) {
  UsbStorageStopExporting();
}

static USBStorageStats GetUSBStats(Y_UNUSED void* context) {
  return UsbStorageGetStats();
}

static ScreenResult OpenUSBStorage(Y_UNUSED void* context) {
  const USBStorageScreenConfig config = {
      .state = &g_usb_storage_state,
      .unmount_card = UnmountCardForUSB,
      .card_num_blocks = CardNumBlocksForUSB,
      .export_card = ExportCardForUSB,
      .export_image = ExportImageForUSB,
      .stop_exporting = StopExportingForUSB,
      .get_stats = GetUSBStats,
      .now_us = time_us_64,
      .set_problem = SetVMManagerProblem,
      .logger = &g_runtime_logger,
      .log_module = &kSystemLogModule,
      .context = NULL,
      .did_export = &g_did_export,
  };
  return USBStorageScreenOpen(&config);
}

static ScreenResult OpenSettings(Y_UNUSED void* context) {
  return SettingsScreenOpen(g_settings);
}

static bool ShouldCloseOnActionResume(
    Y_UNUSED void* context, Y_UNUSED uint8_t action) {
  if (g_did_export) {
    g_did_export = false;
    return true;
  }
  return false;
}

static const LauncherMenuAction kLauncherActions[] = {
    {"Manage VMs", OpenVMManager},
    {"USB mass storage", OpenUSBStorage},
    {"Settings", OpenSettings},
};

// Show the launcher menu. selected is the index in g_vms of the VM selected
// when it opens, and countdown_ms how long it counts down to starting that VM
// by itself, or 0 for no countdown. Kept out of line, so that its arguments are
// off core 0's stack while the menu shows.
static __noinline void OpenMenu(
    uint8_t* copy_buffer, uint8_t selected, uint32_t countdown_ms) {
  const LauncherMenuScreenConfig config = {
      .vms = g_vms,
      .actions = kLauncherActions,
      .num_actions = sizeof(kLauncherActions) / sizeof(kLauncherActions[0]),
      .context = copy_buffer,
      .should_close_on_resume = ShouldCloseOnActionResume,
      .selected = selected,
      .countdown_ms = countdown_ms,
      .now_us = time_us_64,
      .exit = &g_exit,
  };
  if (!ScreenStackShow(&g_screen_stack, LauncherMenuScreenOpen(&config))) {
    panic("no screen to show");
  }
}

// What the start found to do.
typedef enum StartResult {
  // A VM was loaded without the launcher menu: the one restarted, or the
  // default with no wait.
  kStartLoadedVM = 0,
  // There is no card, so the built-in floppy boots.
  kStartNoCard,
  // The launcher menu shows, and waits for a key or the countdown.
  kStartShowsMenu,
} StartResult;

// Read the card's VMs and settings, and the note a reset or power off left,
// and either load a VM to start at once into *vm or show the launcher menu.
// Kept out of line, so that what only the start needs is off core 0's stack
// while the launcher menu shows.
static __noinline StartResult Start(uint8_t* copy_buffer, VMConfig* vm) {
  StartNote note = {0};
  const bool was_noted = TakeStartNote(&note);
  ReadVMList(g_vms);
  // The VM selected: the default, or the one a power off left.
  uint8_t selected = 0;
  const bool were_settings_read = ReadSettings(&selected);
  // Without a card there is no VM to start, or card to put on USB.
  if (DiskImageMountCard() != kDiskImageOpen) {
    return kStartNoCard;
  }
  if (was_noted) {
    SYSTEM_INFO(
        note.intent == kStartIntentRestart ? "restarting" : "powered_off",
        Y_LOG_STRING("name", note.name));
    const uint8_t index = VMListFind(g_vms, note.name);
    if (index < kVMListMaxVMs) {
      selected = index;
      if (note.intent == kStartIntentRestart && LoadSelectedVM(index, vm)) {
        return kStartLoadedVM;
      }
    }
  } else if (
      were_settings_read && g_settings->boot_delay == 0 && g_vms->num_vms > 0 &&
      LoadSelectedVM(selected, vm)) {
    return kStartLoadedVM;
  }
  const bool is_counting =
      !was_noted && g_settings->boot_delay != kCardSettingsBootDelayNever &&
      g_settings->boot_delay > 0 && g_vms->num_vms > 0;
  if (were_settings_read && g_init_status->clock_revert != kClockRevertNone) {
    char message[kTextColumns + 1];
    InitFormatClockRevert(g_init_status, message, sizeof(message));
    StatusBarSetProblem(message);
  }
  OpenMenu(
      copy_buffer, selected,
      is_counting ? (uint32_t)g_settings->boot_delay * kMillisecondsPerSecond
                  : 0);
  return kStartShowsMenu;
}

// Act on why the launcher menu closed. Returns true when a VM is to start:
// the one selected, loaded into *vm.
//
// Otherwise it shows the menu again, without counting down, and returns
// false. That is after USB mass storage gave the card to the host, with the
// card read again; or when the selected VM's vm.cfg does not read, with its
// problem shown and it still selected.
static __noinline bool HandleMenuExit(uint8_t* copy_buffer, VMConfig* vm) {
  uint8_t selected = g_exit.vm;
  if (g_exit.reason == kLauncherMenuExitAction) {
    // The host may have added VMs, removed them, or changed the settings.
    ReadVMList(g_vms);
    ReadSettings(&selected);
  } else if (LoadSelectedVM(g_exit.vm, vm)) {
    return true;
  }
  OpenMenu(copy_buffer, selected, 0);
  return false;
}

// Launcher mode's groups of a report, after the system's: the display, the VMs
// on the card, and the screen showing.
static void Report(const DebugCommand* command) {
  DebugCommandReportSystem(command);
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "display",
      Y_LOG_BOOL("on", DisplayPowerIsOn()),
      Y_LOG_UINT("timeout_s", g_settings->display_timeout),
      Y_LOG_STRING("font", Font4x10Name(g_settings->font)));
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "vm", Y_LOG_STRING("name", ""),
      Y_LOG_UINT("vms", g_vms->num_vms));
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "menu", Y_LOG_BOOL("open", true),
      Y_LOG_STRING("page", ScreenStackPageName(&g_screen_stack)),
      g_settings->boot_delay == kCardSettingsBootDelayNever
          ? Y_LOG_STRING("boot_delay", "never")
          : Y_LOG_UINT("boot_delay", g_settings->boot_delay),
      Y_LOG_UINT(
          "system_clock_mhz",
          SettingsSystemClockMHz(g_settings->system_clock)));
  DebugCommandReplyOk(&g_runtime_logger, command);
}

// Answer a command: report here, and screen with no_guest, as no guest runs
// yet; any other with DebugCommandRunCommon().
static void RunCommand(const DebugCommand* command) {
  if (DebugCommandIs(command, "report")) {
    Report(command);
  } else if (DebugCommandIs(command, "screen")) {
    DebugCommandReplyError(&g_runtime_logger, command, "no_guest");
  } else {
    DebugCommandRunCommon(command);
  }
}

// Answer the command the host has sent, if a whole one is in. Kept out of
// line, so that the command is off core 0's stack while the loop runs.
static __noinline void PollCommand(void) {
  DebugCommand command;
  if (DebugCommandPoll(&command)) {
    RunCommand(&command);
  }
}

// Draw the screen showing, and send it to core 1 if it drew. Every box the
// launcher draws is the size of a list at least, so a new one covers the
// last, and there is no guest's screen to draw under it.
static void DrawScreen(void) {
  DisplayBox* box = DisplayBeginBox();
  if (box != NULL && ScreenStackDraw(&g_screen_stack, box)) {
    DisplayEndBox();
  }
}

bool LauncherRun(
    const InitStatus* init_status, VMList* vms, Settings* settings,
    uint8_t* copy_buffer, VMConfig* vm) {
  g_init_status = init_status;
  g_vms = vms;
  g_settings = settings;
  switch (Start(copy_buffer, vm)) {
    case kStartLoadedVM:
      DisplayPowerFlush(true);
      // A problem shown at the start is the launcher's, and goes with it.
      StatusBarClearProblem();
      return true;
    case kStartNoCard:
      return false;
    case kStartShowsMenu:
      break;
  }
  absolute_time_t next_status_at = get_absolute_time();
  for (;;) {
    InitClockTrialTick();
    PollCommand();
    const bool was_display_on = DisplayPowerIsOn();
    SouthbridgeKeyEvent key;
    const bool was_pressed = SouthbridgePollKey(&key) || TypingNext(&key);
    if (was_pressed && !DisplayPowerConsumeWakeKey(key, true)) {
      const UIKeyEvent ui = KeymapToUIKey(key);
      if (ui.is_pressed) {
        StatusBarClearProblem();
      }
      if (!ScreenStackHandleKey(&g_screen_stack, ui)) {
        panic("screens nested past %d", kScreenStackMax);
      }
      DisplayPowerResetTimer();
    }
    if (ScreenStackIsOpen(&g_screen_stack)) {
      if (!ScreenStackTick(&g_screen_stack)) {
        panic("screens nested past %d", kScreenStackMax);
      }
    }
    // The launcher menu closes once it has decided: a VM to start, which may
    // not load, or after USB mass storage, the card to be read again. A
    // problem it showed goes with it, as the emulator's rows have nothing to
    // clear it.
    if (!ScreenStackIsOpen(&g_screen_stack) &&
        HandleMenuExit(copy_buffer, vm)) {
      DisplayPowerResetTimer();
      DisplayPowerFlush(true);
      StatusBarClearProblem();
      return true;
    }
    // The rows are updated at once after a key or wake, so that the keys of the
    // screen it led to show without waiting for the next update.
    if (DisplayPowerIsOn() &&
        (!was_display_on || was_pressed || time_reached(next_status_at))) {
      next_status_at = make_timeout_time_ms(kStatusUpdateMs);
      LauncherStatusBarUpdate(ScreenStackHint(&g_screen_stack));
    }
    if (DisplayPowerIsOn()) {
      DrawScreen();
    }
    const bool is_exporting = UsbStorageGetStats().is_exporting;
    if ((ScreenStackIsOpen(&g_screen_stack) &&
         LauncherMenuScreenIsCounting()) ||
        is_exporting) {
      DisplayPowerResetTimer();
    }
    DisplayPowerTick(!is_exporting);
    sleep_ms(kPollMs);
  }
}
