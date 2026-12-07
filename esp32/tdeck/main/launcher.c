#include "launcher.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "battery.h"
#include "console.h"
#include "display.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_psram.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "keyboard.h"
#include "keymap.h"
#include "lcd.h"
#include "sdkconfig.h"
#include "settings_screen.h"
#include "shared/debug/debug_protocol.h"
#include "shared/fonts/font_4x9.h"
#include "shared/ui/box.h"
#include "shared/ui/launcher_menu_screen.h"
#include "shared/ui/screen.h"
#include "shared/vm/vm_config_fatfs.h"
#include "speaker.h"

enum {
  // Written to g_start_note.marker across esp_restart().
  kStartNoteMarker = 0x5747A27E,

  // Poll and refresh cadences while the launcher menu is open.
  kPollMs = 10,
  kStatusUpdateUs = 100 * 1000,
  kBatteryReadUs = 10 * 1000 * 1000,
  kProblemShownMs = 4000,
  kProblemPollMs = 100,

  kStatusHintEndColumn = 70,
  kMillisecondsPerSecond = 1000,

  // Text attributes for the status row.
  kAttrDim = 0x08,
  kAttrNormal = 0x07,
  kAttrBright = 0x0F,
};

typedef struct StartNote {
  uint32_t marker;
  StartIntent intent;
  char name[kVMNameLength + 1];
} StartNote;

// Survives esp_restart() without surviving power cycles, matching PicoCalc's
// __uninitialized_ram start note.
RTC_NOINIT_ATTR static StartNote g_start_note;

static const char kLauncherHint[] = "\x18\x19=Move  Click/Enter=Select";

static VMList* g_vms;
static Settings* g_settings;
static ScreenStack g_screen_stack;
static LauncherMenuExit g_exit;
static DebugCommandReader g_command_reader;

static bool g_is_display_on = true;
static int64_t g_last_key_us;
static uint64_t g_waking_keys;
static bool g_is_dollar_held;
static BatteryReading g_battery;
static int64_t g_next_battery_us;

static uint8_t g_shown_columns;
static uint8_t g_shown_rows;
static bool g_has_shown_box;
static char g_problem[kDisplayColumns + 1];

static uint64_t NowUs(void) { return (uint64_t)esp_timer_get_time(); }

void LauncherLeaveStartNote(StartIntent intent, const char* name) {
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

static void SetDisplayOn(bool is_on) {
  g_is_display_on = is_on;
  DisplaySetPower(is_on);
  KeyboardSetBacklight(is_on ? g_settings->keyboard_backlight : 0);
  STARTUP_INFO(is_on ? "display_on" : "display_off");
}

static uint8_t PutTextBounded(
    DisplayTextRow* row, uint8_t column, uint8_t end_column, const char* text,
    uint8_t attr) {
  for (; *text != '\0' && column < end_column; ++text, ++column) {
    row->chars[column] = (uint8_t)*text;
    row->attrs[column] = attr;
  }
  return column;
}

static void PutBattery(DisplayTextRow* row, uint8_t column) {
  enum {
    kNumCells = 5,
    kCell = 0xDD,
    kAttrGreen = 0x0A,
    kAttrYellow = 0x0E,
    kAttrRed = 0x0C,
  };
  if (!g_battery.is_ok) {
    return;
  }
  if (g_battery.is_external) {
    PutTextBounded(
        row, (uint8_t)(column + kNumCells + 1), kDisplayColumns, " USB",
        kAttrNormal);
    return;
  }
  const uint8_t percent = g_battery.percent;
  const uint8_t attr = percent < 20   ? kAttrRed
                       : percent < 50 ? kAttrYellow
                                      : kAttrGreen;
  const uint8_t num_full = (uint8_t)((percent + 19) / 20);
  for (uint8_t i = 0; i < kNumCells; ++i) {
    row->chars[column + i] = kCell;
    row->attrs[column + i] = i < num_full ? attr : kAttrDim;
  }
  char text[5];
  snprintf(text, sizeof(text), "%3u%%", percent);
  PutTextBounded(
      row, (uint8_t)(column + kNumCells + 1), kDisplayColumns, text,
      kAttrNormal);
}

static void SendStatus(void) {
  DisplayTextRow* row = DisplayBeginStatus();
  if (row == NULL) {
    return;
  }
  for (uint8_t i = 0; i < kDisplayColumns; ++i) {
    row->chars[i] = ' ';
    row->attrs[i] = kAttrNormal;
  }
  if (g_problem[0] != '\0') {
    PutTextBounded(row, 1, kStatusHintEndColumn, g_problem, kAttrBright);
  } else {
    PutTextBounded(
        row, 1, kStatusHintEndColumn, ScreenStackHint(&g_screen_stack),
        kAttrNormal);
  }
  PutBattery(row, 70);
  DisplayEndStatus();
}

static void LogIgnoredVMKey(const char* path, const char* key, void* context) {
  (void)context;
  STARTUP_WARN(
      "vm_config_key_ignored", Y_LOG_STRING("path", path),
      Y_LOG_STRING("key", key));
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
  if (VMConfigFatFsRead(entry, vm, LogIgnoredVMKey, NULL, problem)) {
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

static ScreenResult OpenSettings(Y_UNUSED void* context) {
  const SettingsScreenConfig config = {
      .settings = g_settings,
      .on_problem = SetProblemCb,
      .context = NULL,
  };
  return SettingsScreenOpen(&config);
}

static const LauncherMenuAction kLauncherActions[] = {
    {"Settings", OpenSettings},
};

static Y_NOINLINE void OpenMenu(uint8_t selected, uint32_t countdown_ms) {
  const LauncherMenuScreenConfig config = {
      .vms = g_vms,
      .actions = kLauncherActions,
      .num_actions = sizeof(kLauncherActions) / sizeof(kLauncherActions[0]),
      .context = NULL,
      .should_close_on_resume = NULL,
      .selected = selected,
      .countdown_ms = countdown_ms,
      .now_us = NowUs,
      .hint = kLauncherHint,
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
  if (g_has_shown_box &&
      (box->columns < g_shown_columns || box->rows < g_shown_rows)) {
    DisplayClear();
  }
  DisplayEndBox();
  g_shown_columns = box->columns;
  g_shown_rows = box->rows;
  g_has_shown_box = true;
}

// ============================================================================
// Debug commands in launcher mode
// ============================================================================

static Y_NOINLINE void RunReport(const DebugCommand* command) {
  DEBUG_COMMAND_REPLY_GROUP(
      &g_startup_logger, command, "system",
      Y_LOG_STRING("runtime", "yax86 tdeck"),
      Y_LOG_UINT("sys_clk_khz", CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ * 1000),
      Y_LOG_STRING("idf", esp_get_idf_version()),
      Y_LOG_UINT("psram_bytes", esp_psram_get_size()),
      Y_LOG_UINT("internal_free", heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
      Y_LOG_UINT("stack_free", uxTaskGetStackHighWaterMark(NULL)));
  const DisplayStats display = DisplayGetStats();
  DEBUG_COMMAND_REPLY_GROUP(
      &g_startup_logger, command, "display", Y_LOG_BOOL("on", g_is_display_on),
      Y_LOG_UINT("timeout_s", g_settings->display_timeout),
      Y_LOG_STRING("font", Font4x9Name(g_settings->font)),
      Y_LOG_UINT("blanks", display.num_blanks));
  DEBUG_COMMAND_REPLY_GROUP(
      &g_startup_logger, command, "backlight",
      Y_LOG_UINT("display", g_settings->display_backlight),
      Y_LOG_UINT("display_max", kLcdMaxBacklight),
      Y_LOG_UINT("keyboard", g_settings->keyboard_backlight));
  const KeyboardStats keyboard = KeyboardGetStats();
  DEBUG_COMMAND_REPLY_GROUP(
      &g_startup_logger, command, "keyboard",
      Y_LOG_BOOL("raw_mode", keyboard.is_raw_mode),
      Y_LOG_UINT("scans", keyboard.num_scans),
      Y_LOG_UINT("read_errors", keyboard.num_read_errors),
      Y_LOG_UINT("ghost_holds", keyboard.num_ghost_holds),
      Y_LOG_UINT("events", keyboard.num_events),
      Y_LOG_UINT("dropped", keyboard.num_dropped),
      Y_LOG_UINT("backlight_sent", keyboard.backlight));
  const SpeakerStats speaker = SpeakerGetStats();
  DEBUG_COMMAND_REPLY_GROUP(
      &g_startup_logger, command, "speaker", Y_LOG_BOOL("ok", speaker.is_ok),
      Y_LOG_UINT("frequency_hz", speaker.frequency_hz),
      Y_LOG_UINT("output_hz", speaker.output_hz),
      Y_LOG_UINT("changes", speaker.num_changes));
  DEBUG_COMMAND_REPLY_GROUP(
      &g_startup_logger, command, "battery", Y_LOG_BOOL("ok", g_battery.is_ok),
      Y_LOG_UINT("millivolts", g_battery.millivolts),
      Y_LOG_BOOL("external", g_battery.is_external),
      Y_LOG_UINT("percent", g_battery.percent),
      Y_LOG_UINT("min_mv", BatteryGetRange().min_millivolts),
      Y_LOG_UINT("max_mv", BatteryGetRange().max_millivolts),
      Y_LOG_UINT("readings", BatteryGetRange().num_readings));
  const SdcardInfo sd = SdcardGetInfo();
  DEBUG_COMMAND_REPLY_GROUP(
      &g_startup_logger, command, "sdcard",
      Y_LOG_STRING("state", SdcardStateName(sd.state)),
      Y_LOG_STRING("name", sd.name), Y_LOG_BOOL("sdhc", sd.is_sdhc),
      Y_LOG_UINT("sectors", sd.num_sectors),
      Y_LOG_UINT("clock_khz", sd.clock_khz),
      Y_LOG_BOOL("boot_signature", sd.has_boot_signature),
      Y_LOG_BOOL("fatfs", sd.is_fatfs_mounted),
      Y_LOG_UINT("root_entries", sd.num_root_entries));
  DEBUG_COMMAND_REPLY_GROUP(
      &g_startup_logger, command, "vm", Y_LOG_STRING("name", ""),
      Y_LOG_UINT("vms", g_vms->num_vms));
  DEBUG_COMMAND_REPLY_GROUP(
      &g_startup_logger, command, "menu", Y_LOG_BOOL("open", true),
      Y_LOG_STRING("page", ScreenStackPageName(&g_screen_stack)),
      g_settings->boot_delay == kSettingsBootDelayNever
          ? Y_LOG_STRING("boot_delay", "never")
          : Y_LOG_UINT("boot_delay", g_settings->boot_delay));
  DebugCommandReplyOk(&g_startup_logger, command);
}

static DebugKeyResult HandleDebugKey(
    void* context, const char* name, DebugKeyAction action) {
  (void)context;
  const KeymapTypingAction keymap_action =
      action == kDebugKeyPress     ? kKeymapPress
      : action == kDebugKeyRelease ? kKeymapRelease
                                   : kKeymapTap;
  switch (KeymapQueueTyping(name, keymap_action)) {
    case kKeymapQueued:
      return kDebugKeyQueued;
    case kKeymapUnknownKey:
      return kDebugKeyUnknown;
    case kKeymapQueueFull:
      return kDebugKeyQueueFull;
  }
  return kDebugKeyUnknown;
}

static void RunBacklight(const DebugCommand* command) {
  const char* display = DebugCommandArgument(command, "display");
  const char* keyboard = DebugCommandArgument(command, "keyboard");
  uint64_t display_level = 0;
  uint64_t keyboard_level = 0;
  if ((display == NULL && keyboard == NULL) ||
      (display != NULL &&
       (!YLogfmtParseUInt(display, &display_level) || display_level < 1 ||
        display_level > kLcdMaxBacklight)) ||
      (keyboard != NULL && (!YLogfmtParseUInt(keyboard, &keyboard_level) ||
                            keyboard_level > UINT8_MAX))) {
    DebugCommandReplyError(&g_startup_logger, command, "bad_level");
    return;
  }
  if (display != NULL) {
    g_settings->display_backlight = (uint8_t)display_level;
    DisplaySetBacklight(g_settings->display_backlight);
  }
  if (keyboard != NULL) {
    g_settings->keyboard_backlight = (uint8_t)keyboard_level;
    if (g_is_display_on) {
      KeyboardSetBacklight(g_settings->keyboard_backlight);
    }
  }
  DebugCommandReplyOk(&g_startup_logger, command);
}

static void RunCommand(const DebugCommand* command) {
  if (DebugCommandIs(command, "ping")) {
    DebugCommandReplyOk(&g_startup_logger, command);
  } else if (DebugCommandIs(command, "report")) {
    RunReport(command);
  } else if (DebugCommandIs(command, "screen")) {
    DebugCommandReplyError(&g_startup_logger, command, "no_guest");
  } else if (DebugCommandIs(command, "key")) {
    DebugCommandRunKey(&g_startup_logger, command, HandleDebugKey, NULL);
  } else if (DebugCommandIs(command, "backlight")) {
    RunBacklight(command);
  } else if (DebugCommandIs(command, "screenshot")) {
    if (!DisplaySendScreenshot(command->id)) {
      DebugCommandReplyError(&g_startup_logger, command, "busy");
    }
  } else {
    DebugCommandReplyError(&g_startup_logger, command, "unknown_command");
  }
}

static void TakeCommands(void) {
  for (;;) {
    const int byte = ConsoleReadByte();
    if (byte < 0) {
      break;
    }
    DebugCommand command;
    if (DebugCommandFeedByte(
            &g_command_reader, (uint8_t)byte, &g_startup_logger, &command)) {
      RunCommand(&command);
    }
  }
}

static bool TakeKey(KeyboardEvent event) {
  const uint64_t bit = 1ull << event.key;
  if (event.is_pressed) {
    g_last_key_us = esp_timer_get_time();
    if (!g_is_display_on) {
      g_waking_keys |= bit;
      SetDisplayOn(true);
      return true;
    }
  } else if (g_waking_keys & bit) {
    g_waking_keys &= ~bit;
    return true;
  }
  if (event.key == kKeyDollar) {
    g_is_dollar_held = event.is_pressed;
  }
  const UIKeyEvent ui = KeymapToUIKey(event, g_is_dollar_held);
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
  if (vms->num_vms == 0) {
    return false;
  }

  uint8_t selected = 0;
  if (were_settings_read && settings->boot_default[0] != '\0') {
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
      were_settings_read && settings->boot_delay == 0 &&
      LoadSelectedVM(selected, vm)) {
    ClearProblem();
    return true;
  }

  const bool is_counting = !was_noted &&
                           settings->boot_delay != kSettingsBootDelayNever &&
                           settings->boot_delay > 0;
  OpenMenu(
      selected, is_counting
                    ? (uint32_t)settings->boot_delay * kMillisecondsPerSecond
                    : 0);

  g_is_display_on = true;
  g_last_key_us = esp_timer_get_time();
  g_waking_keys = 0;
  g_is_dollar_held = false;
  g_next_battery_us = 0;
  int64_t next_status_us = 0;

  for (;;) {
    TakeCommands();
    if (esp_timer_get_time() >= g_next_battery_us) {
      g_next_battery_us = esp_timer_get_time() + kBatteryReadUs;
      g_battery = BatteryRead();
    }
    const bool was_display_on = g_is_display_on;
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
          LoadSelectedVM(g_exit.vm, vm)) {
        if (!g_is_display_on) {
          SetDisplayOn(true);
        }
        ClearProblem();
        DisplayClear();
        return true;
      }
      OpenMenu(g_exit.vm, 0);
    }
    if (g_is_display_on && (!was_display_on || did_take_key ||
                            esp_timer_get_time() >= next_status_us)) {
      next_status_us = esp_timer_get_time() + kStatusUpdateUs;
      SendStatus();
    }
    if (g_is_display_on) {
      DrawScreen();
    }
    if (ScreenStackIsOpen(&g_screen_stack) && LauncherMenuScreenIsCounting()) {
      g_last_key_us = esp_timer_get_time();
    } else if (
        g_is_display_on && settings->display_timeout > 0 &&
        esp_timer_get_time() - g_last_key_us >
            (int64_t)settings->display_timeout * 1000000) {
      SetDisplayOn(false);
    }
    vTaskDelay(pdMS_TO_TICKS(kPollMs));
  }
}
