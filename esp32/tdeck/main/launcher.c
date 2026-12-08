#include "launcher.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "console.h"
#include "debug_command.h"
#include "display.h"
#include "display_power.h"
#include "esp_attr.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "keyboard.h"
#include "keymap.h"
#include "settings_screen.h"
#include "shared/debug/debug_protocol.h"
#include "shared/fonts/font_4x9.h"
#include "shared/ui/box.h"
#include "shared/ui/launcher_menu_screen.h"
#include "shared/ui/screen.h"
#include "shared/ui/usb_storage_screen_fatfs.h"
#include "shared/ui/vm_manager_screen_fatfs.h"
#include "shared/vm/vm_config_fatfs.h"
#include "speaker.h"
#include "status_bar.h"
#include "usb_storage.h"

enum {
  // Written to g_start_note.marker across esp_restart().
  kStartNoteMarker = 0x5747A27E,

  // Poll and refresh cadences while the launcher menu is open.
  kPollMs = 10,
  kStatusUpdateUs = 100 * 1000,
  kProblemShownMs = 4000,
  kProblemPollMs = 100,

  kMillisecondsPerSecond = 1000,
};

typedef struct StartNote {
  uint32_t marker;
  StartIntent intent;
  char name[kVMNameLength + 1];
} StartNote;

// Survives esp_restart() without surviving power cycles, matching PicoCalc's
// __uninitialized_ram start note.
RTC_NOINIT_ATTR static StartNote g_start_note;

static VMList* g_vms;
static Settings* g_settings;
static ScreenStack g_screen_stack;
static LauncherMenuExit g_exit;

static bool g_is_dollar_held;
static bool g_is_sym_held;
static uint8_t g_shown_columns;
static uint8_t g_shown_rows;
static bool g_has_shown_box;
static char g_problem[kDisplayColumns + 1];

static uint64_t NowUs(void) { return (uint64_t)esp_timer_get_time(); }

void LauncherRestart(StartIntent intent, const char* name) {
  g_start_note.intent = intent;
  snprintf(
      g_start_note.name, sizeof(g_start_note.name), "%s",
      name != NULL ? name : "");
  g_start_note.marker = kStartNoteMarker;
  esp_restart();
}

static bool TakeStartNote(StartNote* note) {
  if (g_start_note.marker != kStartNoteMarker) {
    return false;
  }
  g_start_note.marker = 0;
  note->intent = g_start_note.intent;
  g_start_note.name[kVMNameLength] = '\0';
  memcpy(note->name, g_start_note.name, sizeof(note->name));
  return true;
}

static void SetProblem(const char* message) {
  snprintf(g_problem, sizeof(g_problem), "%s", message);
}

static void SetProblemCb(Y_UNUSED void* context, const char* message) {
  SetProblem(message);
}

static void ClearProblem(void) { g_problem[0] = '\0'; }

static void SendStatusHint(const char* hint) {
  DisplayTextRow* row = DisplayBeginStatus();
  if (row == NULL) {
    return;
  }
  StatusBarClear(row);
  if (g_problem[0] != '\0') {
    StatusBarPutTextBounded(
        row, 1, kStatusBarHintEndColumn, g_problem, kStatusBarAttrBright);
  } else {
    StatusBarPutTextBounded(
        row, 1, kStatusBarHintEndColumn, hint, kStatusBarAttrNormal);
  }
  StatusBarPutBattery(row, kStatusBarBatteryColumn, StatusBarGetBattery());
  DisplayEndStatus();
}

static void SendStatus(void) {
  SendStatusHint(ScreenStackHint(&g_screen_stack));
}

static void CommitBox(const DisplayBox* box) {
  if (g_has_shown_box &&
      (box->columns < g_shown_columns || box->rows < g_shown_rows)) {
    DisplayClear();
  }
  DisplayEndBox();
  g_shown_columns = box->columns;
  g_shown_rows = box->rows;
  g_has_shown_box = true;
}

static void LogIgnoredVM(
    const char* path, const char* key, const char* value, void* context) {
  (void)context;
  if (value == NULL) {
    STARTUP_WARN(
        "vm_config_key_ignored", Y_LOG_STRING("path", path),
        Y_LOG_STRING("key", key));
  } else {
    STARTUP_WARN(
        "vm_config_value_ignored", Y_LOG_STRING("path", path),
        Y_LOG_STRING("key", key), Y_LOG_STRING("value", value));
  }
}

static Y_NOINLINE void SaveBootDefault(const char* name) {
  if (strcasecmp(g_settings->boot_default, name) == 0) {
    return;
  }
  char problem[kConfigFileProblemLength + 1];
  if (SettingsSaveBootDefault(g_settings, name, problem)) {
    STARTUP_INFO("boot_default_saved", Y_LOG_STRING("name", name));
    return;
  }
  char message[kDisplayColumns + 1];
  snprintf(
      message, sizeof(message), "Could not save boot_default: %.40s", problem);
  STARTUP_WARN("boot_default_not_saved", Y_LOG_STRING("problem", problem));
  SetProblem(message);
  const int64_t until_us =
      esp_timer_get_time() + (int64_t)kProblemShownMs * 1000;
  while (esp_timer_get_time() < until_us) {
    SendStatus();
    vTaskDelay(pdMS_TO_TICKS(kProblemPollMs));
  }
  ClearProblem();
}

static Y_NOINLINE bool LoadSelectedVM(uint8_t index, VMConfig* vm) {
  const VMEntry* entry = &g_vms->vms[index];
  char problem[kVMProblemLength + 1];
  if (VMConfigFatFsRead(entry, vm, LogIgnoredVM, NULL, problem)) {
    STARTUP_INFO(
        "vm_loaded", Y_LOG_STRING("path", entry->path),
        Y_LOG_STRING(
            "video_adapter", VMConfigVideoAdapterName(vm->video_adapter)),
        Y_LOG_UINT("memory_kb", vm->memory_kb),
        Y_LOG_STRING("speed", VMConfigSpeedName(vm->speed)));
    SaveBootDefault(entry->name);
    return true;
  }
  char message[kDisplayColumns + 1];
  snprintf(message, sizeof(message), "%s: %s", entry->name, problem);
  SetProblem(message);
  STARTUP_WARN(
      "vm_config_problem", Y_LOG_STRING("path", entry->path),
      Y_LOG_STRING("problem", problem));
  return false;
}

static bool SaveVMManagerBootDefault(
    const char* name, Y_UNUSED void* context,
    char problem[kVMProblemLength + 1]) {
  return SettingsSaveBootDefault(g_settings, name, problem);
}

static void SetVMManagerProblem(const char* problem, Y_UNUSED void* context) {
  SetProblem(problem);
}

static void DrawVMManagerProgress(
    const char* title, const char* what, uint64_t done, uint64_t total,
    Y_UNUSED void* context) {
  SendStatusHint("");
  DisplayBox* box = DisplayBeginBox();
  if (box == NULL) {
    return;
  }
  VMManagerFormatProgressBox(box, title, what, done, total);
  CommitBox(box);
}

static ScreenResult OpenVMManager(Y_UNUSED void* context) {
  uint32_t copy_buffer_size = 0;
  uint8_t* copy_buffer = SdcardGetTransferBuffer(&copy_buffer_size);
  const VMManagerConfig config = {
      .vms = g_vms,
      .copy_buffer = copy_buffer,
      .copy_buffer_size = copy_buffer_size,
      .direct_memory_limit_bytes = Y_PLATFORM_MAX_CONVENTIONAL_MEMORY_SIZE,
      .boot_default = g_settings->boot_default,
      .save_boot_default = SaveVMManagerBootDefault,
      .now_us = NowUs,
      .set_problem = SetVMManagerProblem,
      .draw_progress = DrawVMManagerProgress,
      .logger = &g_startup_logger,
      .log_module = &kRuntimeLogModule,
  };
  return VMManagerScreenOpen(&config);
}

static bool g_did_export;
EXT_RAM_BSS_ATTR static USBStorageScreenState g_usb_storage_state;

static void UnmountCardForUSB(Y_UNUSED void* context) { SdcardUnmount(); }

static uint32_t CardNumBlocksForUSB(Y_UNUSED void* context) {
  return SdcardGetInfo().num_sectors;
}

static bool ExportCardForUSB(Y_UNUSED void* context) {
  if (!UsbStorageExportCard()) {
    SdcardRemount();
    return false;
  }
  return true;
}

static bool ExportImageForUSB(DiskImage* image, Y_UNUSED void* context) {
  return UsbStorageExportImage(image);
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
      .now_us = NowUs,
      .set_problem = SetVMManagerProblem,
      .logger = &g_startup_logger,
      .log_module = &kRuntimeLogModule,
      .context = NULL,
      .did_export = &g_did_export,
  };
  return USBStorageScreenOpen(&config);
}

static ScreenResult OpenSettings(Y_UNUSED void* context) {
  const SettingsScreenConfig config = {
      .settings = g_settings,
      .logger = &g_startup_logger,
      .can_save = NULL,
      .is_list_sized = true,
      .on_problem = SetProblemCb,
      .context = NULL,
  };
  return SettingsScreenOpen(&config);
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

static Y_NOINLINE void OpenMenu(uint8_t selected, uint32_t countdown_ms) {
  const LauncherMenuScreenConfig config = {
      .vms = g_vms,
      .actions = kLauncherActions,
      .num_actions = sizeof(kLauncherActions) / sizeof(kLauncherActions[0]),
      .context = NULL,
      .should_close_on_resume = ShouldCloseOnActionResume,
      .selected = selected,
      .countdown_ms = countdown_ms,
      .now_us = NowUs,
      .exit = &g_exit,
  };
  if (!ScreenStackShow(&g_screen_stack, LauncherMenuScreenOpen(&config))) {
    STARTUP_ERROR("launcher_open_failed");
  }
}

static void DrawScreen(void) {
  DisplayBox* box = DisplayBeginBox();
  if (box == NULL) {
    return;
  }
  if (!ScreenStackDraw(&g_screen_stack, box)) {
    return;
  }
  CommitBox(box);
}

static Y_NOINLINE void RunReport(const DebugCommand* command) {
  DebugCommandReportSystem(&g_startup_logger, command);
  const DisplayStats display = DisplayGetStats();
  DEBUG_COMMAND_REPLY_GROUP(
      &g_startup_logger, command, "display",
      Y_LOG_BOOL("on", DisplayPowerIsOn()),
      Y_LOG_UINT("timeout_s", DisplayPowerGetTimeout()),
      Y_LOG_STRING("font", Font4x9Name(g_settings->font)),
      Y_LOG_UINT("blanks", display.num_blanks));
  DebugCommandReportPeripherals(
      &g_startup_logger, command, StatusBarGetBattery());
  DebugCommandReportSdcard(&g_startup_logger, command, false);
  const USBStorageStats usb = UsbStorageGetStats();
  DEBUG_COMMAND_REPLY_GROUP(
      &g_startup_logger, command, "usb",
      Y_LOG_BOOL("exporting", usb.is_exporting),
      Y_LOG_STRING("image", usb.image_path != NULL ? usb.image_path : ""),
      Y_LOG_BOOL("connected", usb.is_connected),
      Y_LOG_BOOL("host_seen", usb.was_seen),
      Y_LOG_BOOL("ejected", usb.was_ejected),
      Y_LOG_UINT("blocks_read", usb.num_blocks_read),
      Y_LOG_UINT("blocks_written", usb.num_blocks_written),
      Y_LOG_UINT("read_us", usb.read_us), Y_LOG_UINT("write_us", usb.write_us),
      Y_LOG_UINT("errors", usb.num_errors));
  DEBUG_COMMAND_REPLY_GROUP(
      &g_startup_logger, command, "vm", Y_LOG_STRING("name", ""),
      Y_LOG_UINT("vms", g_vms->num_vms));
  DEBUG_COMMAND_REPLY_GROUP(
      &g_startup_logger, command, "menu", Y_LOG_BOOL("open", true),
      Y_LOG_STRING("page", ScreenStackPageName(&g_screen_stack)),
      g_settings->boot_delay == kCardSettingsBootDelayNever
          ? Y_LOG_STRING("boot_delay", "never")
          : Y_LOG_UINT("boot_delay", g_settings->boot_delay));
  DebugCommandReplyOk(&g_startup_logger, command);
}

static void RunCommand(const DebugCommand* command) {
  if (DebugCommandIs(command, "report")) {
    RunReport(command);
  } else if (DebugCommandIs(command, "screen")) {
    DebugCommandReplyError(&g_startup_logger, command, "no_guest");
  } else {
    DebugCommandRunCommon(&g_startup_logger, command);
  }
}

static void TakeCommands(void) {
  DebugCommand command;
  while (DebugCommandPoll(&g_startup_logger, &command)) {
    RunCommand(&command);
  }
}

static bool TakeKey(KeyboardEvent event) {
  if (DisplayPowerConsumeWakeKey(event, &g_startup_logger)) {
    return true;
  }
  if (event.key == kKeyDollar) {
    g_is_dollar_held = event.is_pressed;
  } else if (event.key == kKeySym) {
    g_is_sym_held = event.is_pressed;
  }
  const UIKeyEvent ui = KeymapToUIKey(event, g_is_dollar_held, g_is_sym_held);
  if (ui.is_pressed) {
    ClearProblem();
  }
  if (!ScreenStackHandleKey(&g_screen_stack, ui)) {
    STARTUP_ERROR("launcher_stack_overflow");
    ScreenStackHide(&g_screen_stack);
  }
  return true;
}

bool LauncherRun(
    const SdcardInfo* sd, VMList* vms, Settings* settings,
    bool were_settings_read, const char* settings_problem, VMConfig* vm) {
  g_vms = vms;
  g_settings = settings;
  vms->num_vms = 0;
  vms->is_truncated = false;
  ClearProblem();
  g_has_shown_box = false;

  StartNote note = {0};
  const bool was_noted = TakeStartNote(&note);

  if (!sd->is_fatfs_mounted) {
    return false;
  }
  VMListFatFsRead(vms);
  if (vms->num_vms == 0 && !(was_noted && note.intent == kStartIntentMenu)) {
    return false;
  }

  uint8_t selected = 0;
  if (settings->boot_default[0] != '\0') {
    const uint8_t found = VMListFind(vms, settings->boot_default);
    if (found < vms->num_vms) {
      selected = found;
    }
  }
  if (!were_settings_read && settings_problem != NULL &&
      settings_problem[0] != '\0') {
    char message[kDisplayColumns + 1];
    snprintf(message, sizeof(message), "YAX86.CFG: %s", settings_problem);
    SetProblem(message);
  }

  if (was_noted) {
    STARTUP_INFO(
        note.intent == kStartIntentRestart ? "restarting" : "powered_off",
        Y_LOG_STRING("name", note.name));
    const uint8_t found = VMListFind(vms, note.name);
    if (found < vms->num_vms) {
      selected = found;
      if (note.intent == kStartIntentRestart && LoadSelectedVM(found, vm)) {
        ClearProblem();
        return true;
      }
    }
  } else if (
      were_settings_read && settings->boot_delay == 0 && vms->num_vms > 0 &&
      LoadSelectedVM(selected, vm)) {
    ClearProblem();
    return true;
  }

  const bool is_counting =
      !was_noted && settings->boot_delay != kCardSettingsBootDelayNever &&
      settings->boot_delay > 0 && vms->num_vms > 0;
  OpenMenu(
      selected, is_counting
                    ? (uint32_t)settings->boot_delay * kMillisecondsPerSecond
                    : 0);

  DisplayPowerResetTimer();
  g_is_dollar_held = false;
  g_is_sym_held = false;
  int64_t next_status_us = 0;

  for (;;) {
    TakeCommands();
    StatusBarPollBattery();
    const bool was_display_on = DisplayPowerIsOn();
    bool did_take_key = false;
    KeyboardEvent event;
    while (KeyboardNextEvent(&event)) {
      did_take_key |= TakeKey(event);
    }
    if (!did_take_key && KeymapNextTyping(&event)) {
      did_take_key |= TakeKey(event);
    }
    if (ScreenStackIsOpen(&g_screen_stack) &&
        !ScreenStackTick(&g_screen_stack)) {
      STARTUP_ERROR("launcher_stack_overflow");
      ScreenStackHide(&g_screen_stack);
    }
    if (!ScreenStackIsOpen(&g_screen_stack)) {
      if (g_exit.reason == kLauncherMenuExitStartVM &&
          g_exit.vm < vms->num_vms && LoadSelectedVM(g_exit.vm, vm)) {
        if (!DisplayPowerIsOn()) {
          DisplayPowerSetOn(true, &g_startup_logger);
        }
        DisplayPowerResetTimer();
        ClearProblem();
        DisplayClear();
        return true;
      }
      uint8_t next_selected = g_exit.vm;
      if (g_exit.reason == kLauncherMenuExitAction) {
        SdcardRemount();
        char reload_problem[kConfigFileProblemLength + 1];
        const bool ok = SettingsRead(g_settings, reload_problem);
        DisplayPowerApplySettings(g_settings);
        DisplaySetFont(g_settings->font);
        if (g_settings->has_display_backlight) {
          DisplayPowerSetDisplayBacklight(g_settings->display_backlight);
        }
        if (g_settings->has_keyboard_backlight) {
          DisplayPowerSetKeyboardBacklight(g_settings->keyboard_backlight);
        }
        SpeakerSetVolume(g_settings->volume);
        if (!ok && reload_problem[0] != '\0') {
          char message[kDisplayColumns + 1];
          snprintf(message, sizeof(message), "YAX86.CFG: %s", reload_problem);
          SetProblem(message);
        }
        VMListFatFsRead(g_vms);
        next_selected = 0;
        if (g_settings->boot_default[0] != '\0') {
          const uint8_t found = VMListFind(g_vms, g_settings->boot_default);
          if (found < g_vms->num_vms) {
            next_selected = found;
          }
        }
      }
      OpenMenu(next_selected, 0);
    }
    if (DisplayPowerIsOn() && (!was_display_on || did_take_key ||
                               esp_timer_get_time() >= next_status_us)) {
      next_status_us = esp_timer_get_time() + kStatusUpdateUs;
      SendStatus();
    }
    if (DisplayPowerIsOn()) {
      DrawScreen();
    }
    const bool is_counting_now =
        ScreenStackIsOpen(&g_screen_stack) && LauncherMenuScreenIsCounting();
    DisplayPowerTick(!is_counting_now, &g_startup_logger);
    if (UsbStorageIsExporting()) {
      UsbStoragePoll(kPollMs);
    } else {
      vTaskDelay(pdMS_TO_TICKS(kPollMs));
    }
  }
}
