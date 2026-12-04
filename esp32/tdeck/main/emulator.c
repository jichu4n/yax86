#include "emulator.h"

#include <stdio.h>

#include "battery.h"
#include "console.h"
#include "core/platform.h"
#include "core/video.h"
#include "display.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_psram.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "keyboard.h"
#include "keymap.h"
#include "lcd.h"
#include "sdcard.h"
#include "sdkconfig.h"
#include "shared/boot/boot_watcher.h"
#include "shared/debug/debug_protocol.h"
#include "speaker.h"
// Generated into the build directory - see main/CMakeLists.txt.
#include "generated/dos_floppy_data.h"

enum {
  kGuestRAMSize = Y_PLATFORM_MAX_CONVENTIONAL_MEMORY_SIZE,

  // Emulated cycles a batch, about ten milliseconds of guest time, as on the
  // PicoCalc. Keys, commands and pacing happen between batches.
  kCyclesPerBatch = 48000,
  kCyclesPerSecond = Y_PLATFORM_CPU_CYCLES_PER_SECOND,
  // A frame is handed to the display 60 times a guest second, and the status
  // row 10.
  kCyclesPerFrame = kCyclesPerSecond / 60,
  kCyclesPerStatus = kCyclesPerSecond / 10,

  // Falling further behind real time than this drops the difference, as the
  // PicoCalc does: a short stall is made up, a long one lost.
  kMaxLagUs = 100 * 1000,
  // Ahead of real time by at least this much, the task sleeps.
  kMinSleepUs = 2000,

  // The BIOS data area's keyboard flags.
  kBIOSKeyboardFlags = 0x417,
  kFlagScrollLock = 0x10,
  kFlagNumLock = 0x20,
  kFlagCapsLock = 0x40,
  kFlagInsert = 0x80,

  // How long with no key before the panel turns off, as a PicoCalc's
  // display_timeout does by default: a static DOS screen can mark the panel.
  kDisplayTimeoutUs = 120 * 1000 * 1000,

  // How often the battery is read, in real time: its voltage moves slowly,
  // and each read is a few hundred microseconds on the emulator's core.
  kBatteryReadUs = 10 * 1000 * 1000,

  // esp32/bench's run peaks under 2KB; the report gives what is left.
  kTaskStackSize = 8 * 1024,
  kTaskCore = 1,
};

// Text attributes for the status row.
enum {
  kAttrDim = 0x08,
  kAttrNormal = 0x07,
  kAttrBright = 0x0F,
  kAttrHeld = 0x1F,
};

EXT_RAM_BSS_ATTR static uint8_t g_guest_ram[kGuestRAMSize];
static uint8_t g_vram[Y_VIDEO_CGA_VRAM_SIZE];
static YPlatformState g_platform;

static BootWatcher g_boot_watcher;
static uint64_t g_boot_instructions;
static uint64_t g_boot_cycles;
static uint64_t g_boot_busy_us;

static DebugCommandReader g_command_reader;

// Guest time against real time.
typedef struct Clock {
  uint64_t cycles;
  uint64_t instructions;
  int64_t start_us;
  // Where the two clocks last agreed.
  int64_t anchor_us;
  uint64_t anchor_cycles;
  uint64_t waited_us;
  uint64_t dropped_us;
  uint64_t command_us;
} Clock;

static Clock g_clock;

// The panel's power, and the keys whose press woke it. A waking press is
// swallowed, with its repeats and release, so waking never types into a
// screen nobody could see; a release of a key held from before the panel went
// off still reaches the guest.
static bool g_is_display_on = true;
static int64_t g_last_key_us;
static uint64_t g_waking_keys;

// The backlights' levels: the display's, 1 to kLcdMaxBacklight, and the
// keyboard's, 0 to 255, off by default as on the PicoCalc. Both go dark with
// the panel and come back with it.
static uint8_t g_display_backlight = kLcdMaxBacklight;
static uint8_t g_keyboard_backlight;

static BatteryReading g_battery;
static int64_t g_next_battery_us;

// ============================================================================
// The machine
// ============================================================================

static uint8_t FloppyReadByte(void* context, uint8_t drive, uint32_t offset) {
  (void)context;
  (void)drive;
  return offset < kDOSFloppyDataSize ? kDOSFloppyData[offset] : 0xFF;
}

// The built-in floppy is in flash, so what the guest writes is dropped.
static void FloppyWriteByte(
    void* context, uint8_t drive, uint32_t offset, uint8_t value) {
  (void)context;
  (void)drive;
  (void)offset;
  (void)value;
}

static void SetSpeakerFrequency(
    YPlatformState* platform, uint32_t frequency_hz) {
  (void)platform;
  SpeakerSetFrequency(frequency_hz);
}

// Returns false, having logged why, if the machine could not be brought up.
static bool StartMachine(Font4x9 font) {
  YPlatformConfig* config = &g_platform.config;
  config->logger_config = &g_machine_log_config;
  config->direct_memory_size = kGuestRAMSize;
  config->direct_memory = g_guest_ram;
  config->vram = g_vram;
  config->video_adapter = Y_VIDEO_ADAPTER_CGA;
  config->set_pc_speaker_frequency = SetSpeakerFrequency;
  config->video_text_font = (YVideoTextFont){
      .glyphs = &(*Font4x9Glyphs(font))[0][0],
      .width = kFont4x9Width,
      .height = kFont4x9Height,
  };
  if (!YPlatformInit(&g_platform)) {
    RUNTIME_ERROR("machine_init_failed");
    return false;
  }
  g_platform.fdc.config.read_image_byte = FloppyReadByte;
  g_platform.fdc.config.write_image_byte = FloppyWriteByte;
  YFDCInsertDisk(&g_platform.fdc, 0, &YFDCFormat360KB);
  return true;
}

static void SendScancodes(KeymapOutput out) {
  for (uint8_t i = 0; i < out.num_scancodes; ++i) {
    YKeyboardHandleKeyPress(&g_platform.keyboard, out.scancodes[i]);
  }
}

static uint32_t NowMs(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void SetDisplayOn(bool is_on) {
  g_is_display_on = is_on;
  DisplaySetPower(is_on);
  KeyboardSetBacklight(is_on ? g_keyboard_backlight : 0);
  RUNTIME_INFO(is_on ? "display_on" : "display_off");
}

// A key event, from the keyboard or a host alike, through the display's
// timeout and on to the keymap.
static void TakeKey(KeyboardEvent event) {
  const uint64_t bit = 1ull << event.key;
  if (event.is_pressed) {
    g_last_key_us = esp_timer_get_time();
    if (!g_is_display_on) {
      g_waking_keys |= bit;
      SetDisplayOn(true);
      return;
    }
  } else if (g_waking_keys & bit) {
    g_waking_keys &= ~bit;
    return;
  }
  SendScancodes(KeymapHandleEvent(event, NowMs()));
}

// Every key the T-Deck has pressed since the last batch, or, if none, one
// from the host, so that typing never runs ahead of the keyboard.
static void TakeKeys(void) {
  bool did_take = false;
  KeyboardEvent event;
  while (KeyboardNextEvent(&event)) {
    TakeKey(event);
    did_take = true;
  }
  if (!did_take && KeymapNextTyping(&event)) {
    TakeKey(event);
  }
  SendScancodes(KeymapTick(NowMs()));
  if (g_is_display_on &&
      esp_timer_get_time() - g_last_key_us > kDisplayTimeoutUs) {
    SetDisplayOn(false);
  }
}

// A batch of kCyclesPerBatch. An invalid opcode is not a stop: an 8088 has
// no invalid opcode exception.
static void RunBatch(void) {
  const uint64_t retired_before = YCPUNumInstructionsRetired(&g_platform.cpu);
  uint32_t consumed = 0;
  for (uint32_t remaining = kCyclesPerBatch; remaining > 0;) {
    const uint32_t start = g_platform.ticks;
    const YPlatformRunStatus status = YPlatformRun(&g_platform, remaining);
    const uint32_t ran = g_platform.ticks - start;
    consumed += ran;
    remaining -= ran < remaining ? ran : remaining;
    if (status != Y_PLATFORM_INVALID) {
      break;
    }
  }
  g_clock.cycles += consumed;
  g_clock.instructions +=
      YCPUNumInstructionsRetired(&g_platform.cpu) - retired_before;
}

// Sleep until real time catches up with guest time, or drop what is too far
// behind to make up.
static void PaceToRealTime(void) {
  const int64_t guest_us =
      g_clock.anchor_us + (int64_t)((g_clock.cycles - g_clock.anchor_cycles) *
                                    1000000 / kCyclesPerSecond);
  const int64_t now_us = esp_timer_get_time();
  const int64_t ahead_us = guest_us - now_us;
  if (ahead_us >= kMinSleepUs) {
    vTaskDelay(pdMS_TO_TICKS(ahead_us / 1000));
    g_clock.waited_us += (uint64_t)(esp_timer_get_time() - now_us);
  } else if (-ahead_us > kMaxLagUs) {
    g_clock.dropped_us += (uint64_t)(-ahead_us);
    g_clock.anchor_us = now_us;
    g_clock.anchor_cycles = g_clock.cycles;
  }
}

static uint64_t BusyUs(void) {
  return (uint64_t)(esp_timer_get_time() - g_clock.start_us) -
         g_clock.waited_us;
}

// ============================================================================
// The boot
// ============================================================================

// DOS asks the date and the time before its prompt, and with no clock to set
// them from, Enter answers both, as pico/bench and pico/picocalc do. The idle
// skip goes on at the prompt, not before, so the boot is dos-boot's.
static void PollBoot(void) {
  if (!BootWatcherPoll(
          &g_boot_watcher, g_vram, &g_platform.keyboard, g_clock.cycles)) {
    return;
  }
  if (g_boot_watcher.stage == kBootStagePrompt) {
    g_boot_instructions = g_clock.instructions;
    g_boot_cycles = g_clock.cycles;
    g_boot_busy_us = BusyUs();
    YPlatformSetDOSIdleSkip(&g_platform, true);
    RUNTIME_INFO(
        "boot", Y_LOG_UINT("instructions", g_boot_instructions),
        Y_LOG_UINT("cycles", g_boot_cycles),
        Y_LOG_UINT("busy_us", g_boot_busy_us));
  } else if (g_boot_watcher.stage == kBootStageFailed) {
    RUNTIME_WARN("boot_timed_out");
  }
}

// ============================================================================
// The status row
// ============================================================================

static uint8_t PutText(
    DisplayTextRow* row, uint8_t column, const char* text, uint8_t attr) {
  for (; *text != '\0' && column < kDisplayColumns; ++text, ++column) {
    row->chars[column] = (uint8_t)*text;
    row->attrs[column] = attr;
  }
  return column;
}

// The battery as five cells, a fifth of a charge each and a cell for each
// fifth begun, then the percentage, as the PicoCalc shows it: green, yellow
// below half and red below a fifth. Code page 437's left half block, which
// leaves a column between cells.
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
    PutText(row, (uint8_t)(column + kNumCells + 1), " USB", kAttrNormal);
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
  PutText(row, (uint8_t)(column + kNumCells + 1), text, kAttrNormal);
}

// The status row: the machine, columns 1 to 18; the layer keys and modifiers
// held, which a T-Deck has no lights for, 21 to 51; the guest's locks while
// on, or that it is booting, 53 to 69; and the battery, 70 to 79. None runs
// into another with everything showing.
static void SendStatus(void) {
  DisplayTextRow* row = DisplayBeginStatus();
  if (row == NULL) {
    return;
  }
  for (uint8_t i = 0; i < kDisplayColumns; ++i) {
    row->chars[i] = ' ';
    row->attrs[i] = kAttrNormal;
  }
  uint8_t column = PutText(row, 1, "yax86", kAttrBright);
  PutText(row, (uint8_t)(column + 1), "640K CGA FD1", kAttrNormal);

  const KeymapHeld held = KeymapGetHeld();
  column = 21;
  column =
      (uint8_t)(PutText(
                    row, column, " Sym ", held.is_sym ? kAttrHeld : kAttrDim) +
                1);
  column =
      (uint8_t)(PutText(
                    row, column, " Fn ", held.is_fn ? kAttrHeld : kAttrDim) +
                1);
  column = (uint8_t)(PutText(
                         row, column, " Ctrl ",
                         held.is_ctrl ? kAttrHeld : kAttrDim) +
                     1);
  column =
      (uint8_t)(PutText(
                    row, column, " Alt ", held.is_alt ? kAttrHeld : kAttrDim) +
                1);
  PutText(row, column, " Shift ", held.is_shift ? kAttrHeld : kAttrDim);

  column = 53;
  if (g_boot_watcher.stage != kBootStagePrompt) {
    PutText(row, column, "Booting", kAttrDim);
  } else {
    const uint8_t flags =
        YPlatformReadMemoryByte(&g_platform, kBIOSKeyboardFlags);
    if (flags & kFlagCapsLock) {
      column = (uint8_t)(PutText(row, column, "CAPS", kAttrBright) + 1);
    }
    if (flags & kFlagNumLock) {
      column = (uint8_t)(PutText(row, column, "NUM", kAttrBright) + 1);
    }
    if (flags & kFlagScrollLock) {
      column = (uint8_t)(PutText(row, column, "SCRL", kAttrBright) + 1);
    }
    if (flags & kFlagInsert) {
      PutText(row, column, "INS", kAttrBright);
    }
  }
  PutBattery(row, 70);
  DisplayEndStatus();
}

// ============================================================================
// Commands
// ============================================================================

static Y_NOINLINE void RunReport(const DebugCommand* command) {
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "system",
      Y_LOG_STRING("runtime", "yax86 tdeck"),
      Y_LOG_UINT("sys_clk_khz", CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ * 1000),
      Y_LOG_STRING("idf", esp_get_idf_version()),
      Y_LOG_UINT("psram_bytes", esp_psram_get_size()),
      Y_LOG_UINT("internal_free", heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
      Y_LOG_UINT("stack_free", uxTaskGetStackHighWaterMark(NULL)));
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "boot",
      Y_LOG_STRING("state", BootWatcherStageName(g_boot_watcher.stage)),
      Y_LOG_UINT("instructions", g_boot_instructions),
      Y_LOG_UINT("cycles", g_boot_cycles),
      Y_LOG_UINT("busy_us", g_boot_busy_us));
  const DisplayStats display = DisplayGetStats();
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "display",
      Y_LOG_STRING("video_adapter", "cga"), Y_LOG_BOOL("on", g_is_display_on),
      Y_LOG_UINT("timeout_s", kDisplayTimeoutUs / 1000000),
      Y_LOG_UINT("blanks", display.num_blanks),
      Y_LOG_UINT("frames", display.num_frames_drawn),
      Y_LOG_UINT("late", display.num_frames_late),
      Y_LOG_UINT("render_us", display.render_us),
      Y_LOG_UINT("send_us", display.send_us),
      Y_LOG_UINT("rows_sent", display.num_rows_sent));
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "backlight",
      Y_LOG_UINT("display", g_display_backlight),
      Y_LOG_UINT("display_max", kLcdMaxBacklight),
      Y_LOG_UINT("keyboard", g_keyboard_backlight));
  const KeyboardStats keyboard = KeyboardGetStats();
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "keyboard",
      Y_LOG_BOOL("raw_mode", keyboard.is_raw_mode),
      Y_LOG_UINT("scans", keyboard.num_scans),
      Y_LOG_UINT("read_errors", keyboard.num_read_errors),
      Y_LOG_UINT("ghost_holds", keyboard.num_ghost_holds),
      Y_LOG_UINT("events", keyboard.num_events),
      Y_LOG_UINT("dropped", keyboard.num_dropped),
      Y_LOG_UINT("backlight_sent", keyboard.backlight));
  const SpeakerStats speaker = SpeakerGetStats();
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "speaker", Y_LOG_BOOL("ok", speaker.is_ok),
      Y_LOG_UINT("frequency_hz", speaker.frequency_hz),
      Y_LOG_UINT("output_hz", speaker.output_hz),
      Y_LOG_UINT("changes", speaker.num_changes));
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "battery", Y_LOG_BOOL("ok", g_battery.is_ok),
      Y_LOG_UINT("millivolts", g_battery.millivolts),
      Y_LOG_BOOL("external", g_battery.is_external),
      Y_LOG_UINT("percent", g_battery.percent),
      Y_LOG_UINT("min_mv", BatteryGetRange().min_millivolts),
      Y_LOG_UINT("max_mv", BatteryGetRange().max_millivolts),
      Y_LOG_UINT("readings", BatteryGetRange().num_readings));
  const SdcardInfo sd = SdcardGetInfo();
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "sdcard",
      Y_LOG_STRING("state", SdcardStateName(sd.state)),
      Y_LOG_STRING("name", sd.name), Y_LOG_BOOL("sdhc", sd.is_sdhc),
      Y_LOG_UINT("sectors", sd.num_sectors),
      Y_LOG_UINT("clock_khz", sd.clock_khz),
      Y_LOG_BOOL("boot_signature", sd.has_boot_signature),
      Y_LOG_UINT("test_bytes", kSdcardTestBytes),
      Y_LOG_UINT("test_read_us", sd.test_read_us),
      Y_LOG_UINT("test_frames_drawn", sd.test_frames_drawn));
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "pacing",
      Y_LOG_UINT(
          "real_us", (uint64_t)(esp_timer_get_time() - g_clock.start_us)),
      Y_LOG_UINT("busy_us", BusyUs()),
      Y_LOG_UINT("waited_us", g_clock.waited_us),
      Y_LOG_UINT("dropped_us", g_clock.dropped_us),
      Y_LOG_UINT("command_us", g_clock.command_us),
      Y_LOG_UINT("cycles", g_clock.cycles),
      Y_LOG_UINT("instructions", g_clock.instructions));
  DebugCommandReplyOk(&g_runtime_logger, command);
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

// Set the backlights: display=1 to kLcdMaxBacklight, keyboard=0 to 255,
// either or both, until there is a setting for them.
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
    DebugCommandReplyError(&g_runtime_logger, command, "bad_level");
    return;
  }
  if (display != NULL) {
    g_display_backlight = (uint8_t)display_level;
    DisplaySetBacklight(g_display_backlight);
  }
  if (keyboard != NULL) {
    g_keyboard_backlight = (uint8_t)keyboard_level;
    if (g_is_display_on) {
      KeyboardSetBacklight(g_keyboard_backlight);
    }
  }
  DebugCommandReplyOk(&g_runtime_logger, command);
}

static void RunCommand(const DebugCommand* command) {
  if (DebugCommandIs(command, "ping")) {
    DebugCommandReplyOk(&g_runtime_logger, command);
  } else if (DebugCommandIs(command, "report")) {
    RunReport(command);
  } else if (DebugCommandIs(command, "screen")) {
    DebugCommandRunScreen(&g_runtime_logger, command, &g_platform.video);
  } else if (DebugCommandIs(command, "key")) {
    DebugCommandRunKey(&g_runtime_logger, command, HandleDebugKey, NULL);
  } else if (DebugCommandIs(command, "backlight")) {
    RunBacklight(command);
  } else if (DebugCommandIs(command, "screenshot")) {
    if (!DisplaySendScreenshot(command->id)) {
      DebugCommandReplyError(&g_runtime_logger, command, "busy");
    }
  } else {
    DebugCommandReplyError(&g_runtime_logger, command, "unknown_command");
  }
}

static void TakeCommands(void) {
  const int64_t start_us = esp_timer_get_time();
  bool did_run = false;
  for (;;) {
    const int byte = ConsoleReadByte();
    if (byte < 0) {
      break;
    }
    DebugCommand command;
    if (DebugCommandFeedByte(
            &g_command_reader, (uint8_t)byte, &g_runtime_logger, &command)) {
      RunCommand(&command);
      did_run = true;
    }
  }
  if (did_run) {
    g_clock.command_us += (uint64_t)(esp_timer_get_time() - start_us);
  }
}

// ============================================================================
// The task
// ============================================================================

static void EmulatorTask(void* argument) {
  if (!StartMachine((Font4x9)(uintptr_t)argument)) {
    // Nothing to run. The display and console carry on, so the log says why.
    vTaskDelete(NULL);
  }
  BootWatcherInit(&g_boot_watcher);
  g_clock.start_us = esp_timer_get_time();
  g_clock.anchor_us = g_clock.start_us;
  g_last_key_us = g_clock.start_us;
  uint64_t next_frame = kCyclesPerFrame;
  uint64_t next_status = 0;
  for (;;) {
    TakeCommands();
    TakeKeys();
    RunBatch();
    // Nothing is drawn while the panel is off: what changes waits in the
    // live state, and the first frame after it comes on draws it.
    if (g_clock.cycles >= next_frame) {
      next_frame += kCyclesPerFrame;
      if (g_is_display_on) {
        DisplaySendFrame(&g_platform.video);
      }
    }
    if (esp_timer_get_time() >= g_next_battery_us) {
      g_next_battery_us = esp_timer_get_time() + kBatteryReadUs;
      g_battery = BatteryRead();
    }
    if (g_clock.cycles >= next_status) {
      next_status += kCyclesPerStatus;
      if (g_is_display_on) {
        SendStatus();
      }
    }
    if (!BootWatcherIsOver(&g_boot_watcher)) {
      PollBoot();
    }
    PaceToRealTime();
  }
}

void EmulatorStart(Font4x9 font) {
  static StaticTask_t task;
  static StackType_t stack[kTaskStackSize];
  xTaskCreateStaticPinnedToCore(
      EmulatorTask, "emulator", kTaskStackSize, (void*)(uintptr_t)font,
      configMAX_PRIORITIES - 2, stack, &task, kTaskCore);
}
