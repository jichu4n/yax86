#include "emulator.h"

#include <stdio.h>

#include "console.h"
#include "core/platform.h"
#include "core/video.h"
#include "debug_command.h"
#include "display.h"
#include "display_power.h"
#include "emulator_menu_screen.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "keyboard.h"
#include "keymap.h"
#include "launcher.h"
#include "sdcard.h"
#include "settings_screen.h"
#include "shared/boot/boot_watcher.h"
#include "shared/debug/debug_protocol.h"
#include "shared/disk/floppy.h"
#include "shared/disk/harddisk.h"
#include "shared/fs/fs_path.h"
#include "shared/pacing/pacer.h"
#include "shared/ui/screen.h"
#include "shared/vm/floppy_session.h"
#include "speaker.h"
#include "status_bar.h"
// Generated into the build directory - see main/CMakeLists.txt.
#include "generated/dos_floppy_data.h"

enum {
  kGuestRAMSize = Y_PLATFORM_MAX_CONVENTIONAL_MEMORY_SIZE,

  // A frame is handed to the display 60 times a guest second, and the status
  // row 10.
  kCyclesPerFrame = Y_PLATFORM_CPU_CYCLES_PER_SECOND / 60,
  kCyclesPerStatus = Y_PLATFORM_CPU_CYCLES_PER_SECOND / 10,

  // Ahead of real time by at least this much, the task sleeps (FreeRTOS tick
  // is 1ms).
  kMinSleepUs = 2000,
  // Poll cadence while the in-VM menu is open and the VM is paused.
  kPausedPollMs = 10,
  // Status row refresh cadence while the menu is open.
  kPausedStatusUs = 100 * 1000,

  // The BIOS data area's keyboard flags and timer tick counter.
  kBIOSKeyboardFlags = 0x417,
  kBIOSNumTicks = 0x46C,
  kPITInputHz = 1193182,
  kPITCountsPerBIOSTick = 65536,
  kFlagScrollLock = 0x10,
  kFlagNumLock = 0x20,
  kFlagCapsLock = 0x40,
  kFlagInsert = 0x80,

  // PC/XT set-1 scancodes for Send Ctrl+Alt+Del.
  kScanCtrl = 0x1D,
  kScanAlt = 0x38,
  kScanDelete = 0x53,
  kScanBreakBit = 0x80,

  // Status row columns reserved for the machine summary (1..19), before the
  // layer keys start at column 21.
  kStatusMachineEndColumn = 20,
  // How long a status-row notification message stays visible after an action.
  kStatusMessageUs = 4 * 1000 * 1000,

  // esp32/bench's run peaks under 2KB; the report gives what is left.
  kTaskStackSize = 8 * 1024,
  kTaskCore = 1,
};

EXT_RAM_BSS_ATTR static uint8_t g_guest_ram[kGuestRAMSize];
static uint8_t g_vram[Y_VIDEO_CGA_VRAM_SIZE];
static YPlatformState g_platform;

static const VMList* g_vms;
static VMConfig* g_vm;
static bool g_has_vm;
static VMSpeed g_speed_mode;
static uint32_t g_guest_ram_size = kGuestRAMSize;

EXT_RAM_BSS_ATTR static FloppyDrives g_floppies;
EXT_RAM_BSS_ATTR static HardDiskDrives g_harddisks;

static BootWatcher g_boot_watcher;
static uint64_t g_boot_instructions;
static uint64_t g_boot_cycles;
static uint64_t g_boot_busy_us;

static Pacer g_pacer;
static uint64_t g_command_us;

static Font4x9 g_font = kFont4x9Default;

// In-VM menu state and hotkey tracking.
typedef struct BoxShown {
  uint8_t columns;
  uint8_t rows;
  bool is_drawn;
} BoxShown;

static ScreenStack g_screen_stack;
static EmulatorMenuExit g_menu_exit;
EXT_RAM_BSS_ATTR static Settings g_settings;
EXT_RAM_BSS_ATTR static EmulatorMenuConfig g_menu_config;
EXT_RAM_BSS_ATTR static StatusScreenLine g_status_lines[kStatusScreenNumLines];
static StatusScreenConfig g_status_config;
static BoxShown g_box_shown;
static bool g_is_box_pending;
static bool g_is_left_shift_held;
static bool g_is_right_shift_held;
static bool g_is_dollar_held;
static bool g_is_sym_held;
// Physical keys held when the menu closed whose releases should not go to the
// guest as stray break codes.
static uint64_t g_swallowed_releases;
static int64_t g_next_paused_status_us;
// Brief feedback message shown on the status row (e.g. after floppy swap or
// speed change) until g_status_message_until_us.
static char g_status_message[kDisplayColumns + 1];
static int64_t g_status_message_until_us;

static Y_NOINLINE void DescribeStatus(
    StatusScreenLine lines[kStatusScreenNumLines]);

// ============================================================================
// The machine
// ============================================================================

static uint64_t NowUs(void) { return (uint64_t)esp_timer_get_time(); }

static uint32_t NowMs(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static YVideoAdapter VideoAdapter(void) {
  return g_has_vm ? g_vm->video_adapter : Y_VIDEO_ADAPTER_CGA;
}

static DiskImageStatus CardStatus(void) {
  const SdcardInfo sd = SdcardGetInfo();
  if (sd.state == kSdcardNoCard) {
    return kDiskImageNoCard;
  }
  if (sd.state != kSdcardReady) {
    return kDiskImageCardNotAnswering;
  }
  return sd.is_fatfs_mounted ? kDiskImageOpen : kDiskImageNoFilesystem;
}

static uint8_t FloppyReadByte(void* context, uint8_t drive, uint32_t offset) {
  (void)context;
  return FloppyDrivesReadByte(&g_floppies, drive, offset);
}

static void FloppyWriteByte(
    void* context, uint8_t drive, uint32_t offset, uint8_t value) {
  (void)context;
  FloppyDrivesWriteByte(&g_floppies, drive, offset, value);
}

static uint8_t HardDiskReadByte(void* context, uint8_t drive, uint32_t offset) {
  (void)context;
  return HardDiskDrivesReadByte(&g_harddisks, drive, offset);
}

static void HardDiskWriteByte(
    void* context, uint8_t drive, uint32_t offset, uint8_t value) {
  (void)context;
  HardDiskDrivesWriteByte(&g_harddisks, drive, offset, value);
}

static void SetSpeakerFrequency(
    YPlatformState* platform, uint32_t frequency_hz) {
  (void)platform;
  SpeakerSetFrequency(frequency_hz);
}

// Open the drives' images on the startup task, before the emulator task takes
// over FatFs. An image named for two drives goes in the first; any image that
// fails to open leaves its drive empty and is logged.
static void OpenDrives(void) {
  const char* paths[kNumVMDrives] = {"", "", "", ""};
  if (g_has_vm) {
    for (uint8_t drive = 0; drive < kNumVMDrives; ++drive) {
      paths[drive] = g_vm->drives[drive];
      for (uint8_t earlier = 0; earlier < drive; ++earlier) {
        if (paths[drive][0] != '\0' &&
            FSIsSamePath(paths[drive], paths[earlier])) {
          STARTUP_WARN(
              "disk_duplicate", Y_LOG_STRING("drive", kVMDriveLabels[drive]),
              Y_LOG_STRING("earlier", kVMDriveLabels[earlier]),
              Y_LOG_STRING("path", paths[drive]));
          paths[drive] = "";
        }
      }
    }
  }
  YFDCDriveType floppy_types[kNumFloppyDrives] = {
      Y_FDC_DRIVE_TYPE_360KB, Y_FDC_DRIVE_TYPE_360KB};
  if (g_has_vm) {
    for (uint8_t floppy = 0; floppy < kNumFloppyDrives; ++floppy) {
      floppy_types[floppy] = g_vm->floppy_types[floppy];
    }
  }
  const FloppyBuiltIn built_in = {
      .data = kDOSFloppyData,
      .size = kDOSFloppyDataSize,
  };
  const DiskImageStatus card = CardStatus();
  DiskImageStatus opened[kNumVMDrives];
  FloppyDrivesOpen(
      &g_floppies, &paths[kVMDriveFD1], floppy_types, built_in, !g_has_vm, card,
      NowUs, &opened[kVMDriveFD1]);
  HardDiskDrivesOpen(&g_harddisks, &paths[kVMDriveHD1], card, NowUs);
  opened[kVMDriveHD1] =
      HardDiskDrivesGetImage(&g_harddisks, kHardDisk1)->status;
  opened[kVMDriveHD2] =
      HardDiskDrivesGetImage(&g_harddisks, kHardDisk2)->status;
  if (!g_has_vm) {
    return;
  }
  for (uint8_t drive = 0; drive < kNumVMDrives; ++drive) {
    if (paths[drive][0] == '\0' || opened[drive] == kDiskImageOpen) {
      continue;
    }
    STARTUP_WARN(
        "disk_open_failed", Y_LOG_STRING("drive", kVMDriveLabels[drive]),
        Y_LOG_STRING("path", paths[drive]),
        Y_LOG_STRING("error", DiskImageDescribeStatus(opened[drive])));
  }
}

// Returns false, having logged why, if the machine could not be brought up.
static bool StartMachine(Font4x9 font) {
  g_guest_ram_size = g_has_vm ? (uint32_t)g_vm->memory_kb * 1024
                              : Y_PLATFORM_MAX_CONVENTIONAL_MEMORY_SIZE;
  YPlatformConfig* config = &g_platform.config;
  config->logger_config = &g_machine_log_config;
  config->direct_memory_size = g_guest_ram_size;
  config->direct_memory = g_guest_ram;
  config->vram = g_vram;
  config->video_adapter = VideoAdapter();
  config->num_floppy_drives =
      g_has_vm && g_vm->is_present[kVMDriveFD2] ? kNumFloppyDrives : 1;
  for (uint8_t drive = 0; drive < config->num_floppy_drives; ++drive) {
    config->floppy_drive_types[drive] =
        g_has_vm ? g_vm->floppy_types[drive] : Y_FDC_DRIVE_TYPE_360KB;
  }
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
  FloppyDrivesAttachDisks(&g_floppies, &g_platform.fdc);
  g_platform.hdc.config.read_image_byte = HardDiskReadByte;
  g_platform.hdc.config.write_image_byte = HardDiskWriteByte;
  HardDiskDrivesAttachDrives(&g_harddisks, &g_platform.hdc);
  return true;
}

static void SendScancodes(KeymapOutput out) {
  for (uint8_t i = 0; i < out.num_scancodes; ++i) {
    YKeyboardHandleKeyPress(&g_platform.keyboard, out.scancodes[i]);
  }
}

static bool RedrawGuest(void) {
  g_platform.video.dirty_state.status = Y_VIDEO_FULL_REDRAW;
  return DisplaySendFrame(&g_platform.video);
}

static void PostStatusMessage(const char* message) {
  snprintf(g_status_message, sizeof(g_status_message), "%s", message);
  g_status_message_until_us = esp_timer_get_time() + kStatusMessageUs;
  // Redraw the status row promptly even while paused inside the menu (e.g.
  // after Eject keeps the drive page open).
  g_next_paused_status_us = 0;
}

static void SetSpeedMode(VMSpeed speed) {
  g_speed_mode = speed;
  PacerSetMaxSpeed(&g_pacer, &g_platform, speed == kVMSpeedMax);
  char message[kDisplayColumns + 1];
  snprintf(
      message, sizeof(message), "Speed set to %s", VMConfigSpeedLabel(speed));
  PostStatusMessage(message);
  RUNTIME_INFO(
      "speed_changed", Y_LOG_STRING("speed", VMConfigSpeedName(speed)));
}

static const DiskImage* GetFloppyImage(
    Y_UNUSED void* context, FloppyDrive drive) {
  return FloppyDrivesGetImage(&g_floppies, drive);
}

static bool IsCardMountedForMenu(void) {
  SdcardWaitReadTest();
  return SdcardGetInfo().is_fatfs_mounted;
}

static DiskImageStatus CardStatusForMenu(Y_UNUSED void* context) {
  SdcardWaitReadTest();
  return CardStatus();
}

static void PostStatusMessageCb(Y_UNUSED void* context, const char* message) {
  PostStatusMessage(message);
}

static FloppySession MakeFloppySession(void) {
  return (FloppySession){
      .drives = &g_floppies,
      .fdc = &g_platform.fdc,
      .vm = g_has_vm ? g_vm : NULL,
      .context = NULL,
      .card_status = CardStatusForMenu,
      .post_message = PostStatusMessageCb,
      .logger = &g_runtime_logger,
      .disk_log_module = &kRuntimeLogModule,
      .system_log_module = &kRuntimeLogModule,
  };
}

static void EjectFloppy(Y_UNUSED void* context, FloppyDrive drive) {
  FloppySession session = MakeFloppySession();
  FloppySessionEject(&session, drive);
}

static void InsertFloppy(
    Y_UNUSED void* context, FloppyDrive drive, const char* path) {
  FloppySession session = MakeFloppySession();
  FloppySessionInsert(&session, drive, path);
}

static void SendCtrlAltDel(void) {
  static const uint8_t kScancodes[] = {
      kScanCtrl,
      kScanAlt,
      kScanDelete,
      kScanDelete | kScanBreakBit,
      kScanAlt | kScanBreakBit,
      kScanCtrl | kScanBreakBit,
  };
  for (size_t i = 0; i < sizeof(kScancodes); ++i) {
    YKeyboardHandleKeyPress(&g_platform.keyboard, kScancodes[i]);
  }
}

static void FlushDisksAndRestart(StartIntent intent) {
  for (uint8_t drive = 0; drive < kNumFloppyDrives; ++drive) {
    DiskImageClose(&g_floppies.images[drive]);
  }
  for (uint8_t drive = 0; drive < kNumHardDisks; ++drive) {
    DiskImageClose(&g_harddisks.images[drive]);
  }
  RUNTIME_INFO(intent == kStartIntentRestart ? "reset" : "power_off");
  LauncherRestart(intent, g_has_vm ? g_vm->entry.name : "");
}

// Track both Shift keys and return true when both are held and the second was
// just pressed.
static bool TrackMenuHotkey(KeyboardEvent event) {
  bool* is_held = NULL;
  if (event.key == kKeyLeftShift) {
    is_held = &g_is_left_shift_held;
  } else if (event.key == kKeyRightShift) {
    is_held = &g_is_right_shift_held;
  } else {
    return false;
  }
  const bool was_held = *is_held;
  *is_held = event.is_pressed;
  return *is_held && !was_held && g_is_left_shift_held && g_is_right_shift_held;
}

static void OpenMenu(void) {
  // Release both Shifts in the guest before pausing so neither stays stuck.
  const uint32_t now_ms = NowMs();
  SendScancodes(KeymapHandleEvent(
      (KeyboardEvent){.key = kKeyLeftShift, .is_pressed = false}, now_ms));
  SendScancodes(KeymapHandleEvent(
      (KeyboardEvent){.key = kKeyRightShift, .is_pressed = false}, now_ms));
  PacerPause(&g_pacer, NowUs());
  SpeakerSetPaused(true);
  g_box_shown.is_drawn = false;
  g_is_box_pending = false;
  g_status_config = (StatusScreenConfig){
      .lines = g_status_lines,
      .describe = DescribeStatus,
      .now_us = NowUs,
  };
  g_menu_config = (EmulatorMenuConfig){
      .num_floppy_drives =
          g_has_vm && !g_vm->is_present[kVMDriveFD2] ? 1 : kNumFloppyDrives,
      .can_power_off = g_has_vm || SdcardGetInfo().is_fatfs_mounted,
      .floppy =
          {
              .context = NULL,
              .floppy_image = GetFloppyImage,
              .insert_floppy = InsertFloppy,
              .eject_floppy = EjectFloppy,
          },
      .speed = &g_speed_mode,
      .set_speed = SetSpeedMode,
      .settings =
          {
              .settings = &g_settings,
              .logger = &g_runtime_logger,
              .can_save = IsCardMountedForMenu,
              .is_list_sized = false,
              .on_problem = PostStatusMessageCb,
              .context = NULL,
          },
      .status = &g_status_config,
      .exit = &g_menu_exit,
  };
  g_status_message_until_us = 0;
  if (!ScreenStackShow(
          &g_screen_stack, EmulatorMenuScreenOpen(&g_menu_config))) {
    RUNTIME_ERROR("menu_open_failed");
    SpeakerSetPaused(false);
    PacerResume(&g_pacer, &g_platform, NowUs());
    return;
  }
  g_next_paused_status_us = 0;
  RUNTIME_INFO("menu_opened");
}

static void CloseMenu(void) {
  SettingsScreenCancelPreview();
  if (g_menu_exit == kEmulatorMenuExitReset) {
    FlushDisksAndRestart(kStartIntentRestart);
  } else if (g_menu_exit == kEmulatorMenuExitPowerOff) {
    FlushDisksAndRestart(kStartIntentMenu);
  }
  if (g_is_left_shift_held) {
    g_swallowed_releases |= 1ull << kKeyLeftShift;
  }
  if (g_is_right_shift_held) {
    g_swallowed_releases |= 1ull << kKeyRightShift;
  }
  PacerResume(&g_pacer, &g_platform, NowUs());
  SpeakerSetPaused(false);
  RedrawGuest();
  if (g_menu_exit == kEmulatorMenuExitCtrlAltDel) {
    RUNTIME_INFO("ctrl_alt_del");
    SendCtrlAltDel();
  }
  RUNTIME_INFO("menu_closed");
}

// A key event, from the keyboard or a host alike, through the display's
// timeout, the menu hotkey, and on to either the menu or the keymap.
static void TakeKey(KeyboardEvent event) {
  if (DisplayPowerConsumeWakeKey(event, &g_runtime_logger)) {
    return;
  }
  const uint64_t bit = 1ull << event.key;
  if (event.key == kKeyDollar) {
    g_is_dollar_held = event.is_pressed;
  } else if (event.key == kKeySym) {
    g_is_sym_held = event.is_pressed;
  }
  const bool menu_was_open = ScreenStackIsOpen(&g_screen_stack);
  const bool is_hotkey = TrackMenuHotkey(event);
  if (!menu_was_open) {
    if (event.is_pressed) {
      g_swallowed_releases &= ~bit;
    } else if (g_swallowed_releases & bit) {
      g_swallowed_releases &= ~bit;
      return;
    }
    SendScancodes(KeymapHandleEvent(event, NowMs()));
    if (is_hotkey) {
      OpenMenu();
    }
    return;
  }
  if (event.is_pressed) {
    g_swallowed_releases |= bit;
  } else {
    g_swallowed_releases &= ~bit;
  }
  if (is_hotkey) {
    ScreenStackHide(&g_screen_stack);
  } else if (!ScreenStackHandleKey(
                 &g_screen_stack,
                 KeymapToUIKey(event, g_is_dollar_held, g_is_sym_held))) {
    RUNTIME_ERROR("menu_stack_overflow");
    ScreenStackHide(&g_screen_stack);
  }
  if (!ScreenStackIsOpen(&g_screen_stack)) {
    CloseMenu();
  }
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
  if (!ScreenStackIsOpen(&g_screen_stack)) {
    SendScancodes(KeymapTick(NowMs()));
  }
  DisplayPowerTick(true, &g_runtime_logger);
}

static void LogSpeedChange(const PacerSpeedChange* change) {
  RUNTIME_INFO(
      "speed_ratio_changed", Y_LOG_UINT("old_x100", change->old_target_x100),
      Y_LOG_UINT("new_x100", change->new_target_x100),
      Y_LOG_STRING("reason", change->reason),
      Y_LOG_UINT("signal", change->signal));
}

// Sleep until real time catches up with guest time, or drop what is too far
// behind to make up.
static void PaceToRealTime(void) {
  const uint64_t now_us = NowUs();
  PacerStepResult step;
  PacerStep(&g_pacer, &g_platform, now_us, &step);
  if (step.speed_change.did_change) {
    LogSpeedChange(&step.speed_change);
  }
  if (step.ahead_us >= kMinSleepUs) {
    vTaskDelay(pdMS_TO_TICKS(step.ahead_us / 1000));
    PacerAddWaited(&g_pacer, NowUs() - now_us);
  }
}

static uint64_t BusyUs(void) { return PacerBusyUs(&g_pacer, NowUs()); }

// ============================================================================
// The boot
// ============================================================================

// DOS asks the date and the time before its prompt, and with no clock to set
// them from, Enter answers both, as pico/bench and pico/picocalc do. The idle
// skip goes on at the prompt, not before, so the boot is dos-boot's.
static void PollBoot(void) {
  if (!BootWatcherPoll(
          &g_boot_watcher, g_vram, &g_platform.keyboard,
          g_pacer.guest_cycles)) {
    return;
  }
  if (g_boot_watcher.stage == kBootStagePrompt) {
    g_boot_instructions = g_pacer.instructions;
    g_boot_cycles = g_pacer.cycles;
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

// The status row: the machine, columns 1 to 19; the layer keys and modifiers
// held, which a T-Deck has no lights for, 21 to 51; the guest's locks while
// on, or that it is booting, 53 to 69; and the battery, 70 to 79. None runs
// into another with everything showing.
static void SendStatus(void) {
  DisplayTextRow* row = DisplayBeginStatus();
  if (row == NULL) {
    return;
  }
  StatusBarClear(row);
  if (esp_timer_get_time() < g_status_message_until_us) {
    StatusBarPutTextBounded(
        row, 1, kStatusBarHintEndColumn, g_status_message,
        kStatusBarAttrBright);
    StatusBarPutBattery(row, kStatusBarBatteryColumn, StatusBarGetBattery());
    DisplayEndStatus();
    return;
  }
  if (ScreenStackIsOpen(&g_screen_stack)) {
    StatusBarPutTextBounded(
        row, 1, kStatusBarHintEndColumn, ScreenStackHint(&g_screen_stack),
        kStatusBarAttrNormal);
    StatusBarPutBattery(row, kStatusBarBatteryColumn, StatusBarGetBattery());
    DisplayEndStatus();
    return;
  }
  const char* label = g_has_vm ? g_vm->entry.name : "yax86";
  uint8_t column = StatusBarPutTextBounded(
      row, 1, kStatusMachineEndColumn, label, kStatusBarAttrBright);
  char summary[20];
  snprintf(
      summary, sizeof(summary), "%uK %s%s", (unsigned)(g_guest_ram_size / 1024),
      VMConfigVideoAdapterLabel(VideoAdapter()), g_has_vm ? "" : " FD1");
  StatusBarPutTextBounded(
      row, (uint8_t)(column + 1), kStatusMachineEndColumn, summary,
      kStatusBarAttrNormal);

  const KeymapHeld held = KeymapGetHeld();
  column = 21;
  column = (uint8_t)(StatusBarPutText(
                         row, column, " Sym ",
                         held.is_sym ? kStatusBarAttrHeld : kStatusBarAttrDim) +
                     1);
  column = (uint8_t)(StatusBarPutText(
                         row, column, " Fn ",
                         held.is_fn ? kStatusBarAttrHeld : kStatusBarAttrDim) +
                     1);
  column =
      (uint8_t)(StatusBarPutText(
                    row, column, " Ctrl ",
                    held.is_ctrl ? kStatusBarAttrHeld : kStatusBarAttrDim) +
                1);
  column = (uint8_t)(StatusBarPutText(
                         row, column, " Alt ",
                         held.is_alt ? kStatusBarAttrHeld : kStatusBarAttrDim) +
                     1);
  StatusBarPutText(
      row, column, " Shift ",
      held.is_shift ? kStatusBarAttrHeld : kStatusBarAttrDim);

  column = 53;
  if (g_boot_watcher.stage != kBootStagePrompt) {
    StatusBarPutText(row, column, "Booting", kStatusBarAttrDim);
  } else {
    const uint8_t flags =
        YPlatformReadMemoryByte(&g_platform, kBIOSKeyboardFlags);
    if (flags & kFlagCapsLock) {
      column = (uint8_t)(StatusBarPutText(
                             row, column, "CAPS", kStatusBarAttrBright) +
                         1);
    }
    if (flags & kFlagNumLock) {
      column =
          (uint8_t)(StatusBarPutText(row, column, "NUM", kStatusBarAttrBright) +
                    1);
    }
    if (flags & kFlagScrollLock) {
      column = (uint8_t)(StatusBarPutText(
                             row, column, "SCRL", kStatusBarAttrBright) +
                         1);
    }
    if (flags & kFlagInsert) {
      StatusBarPutText(row, column, "INS", kStatusBarAttrBright);
    }
  }
  StatusBarPutBattery(row, kStatusBarBatteryColumn, StatusBarGetBattery());
  DisplayEndStatus();
}

// ============================================================================
// Status page & menu drawing
// ============================================================================

static uint64_t GuestClockMs(void) {
  uint64_t ticks = 0;
  for (uint32_t i = 0; i < 4; ++i) {
    ticks |= (uint64_t)YPlatformReadMemoryByte(&g_platform, kBIOSNumTicks + i)
             << (8 * i);
  }
  return ticks * kPITCountsPerBIOSTick * 1000 / kPITInputHz;
}

static size_t Filled(int written, size_t size) {
  if (written < 0) {
    return 0;
  }
  return (size_t)written < size ? (size_t)written : size - 1;
}

static size_t FormatDriveSummary(
    char* buffer, size_t size, const char* label, const DiskImage* image) {
  if (image->status != kDiskImageOpen) {
    return Filled(
        snprintf(
            buffer, size, "%s %s  ", label,
            DiskImageDescribeStatus(image->status)),
        size);
  }
  return Filled(
      snprintf(
          buffer, size, "%s %lur %luw  ", label,
          (unsigned long)image->stats.num_sector_reads,
          (unsigned long)image->stats.num_sector_writes),
      size);
}

static Y_NOINLINE void DescribeStatus(
    StatusScreenLine lines[kStatusScreenNumLines]) {
  static const char* const kLabels[kStatusScreenNumLines] = {
      "System", "Boot", "Speed", "Clock", "Display", "Floppy", "Hard disk",
  };
  for (uint8_t i = 0; i < kStatusScreenNumLines; ++i) {
    lines[i].label = kLabels[i];
  }
  const size_t size = sizeof(lines[0].value);
  snprintf(
      lines[0].value, size, "ESP32-S3 %u MHz, %uK RAM, %luK free",
      (unsigned)CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
      (unsigned)(g_guest_ram_size / 1024),
      (unsigned long)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));

  if (g_boot_watcher.stage == kBootStagePrompt && g_boot_busy_us > 0) {
    const uint32_t permille =
        (uint32_t)(g_boot_cycles * 1000 * 1000000 /
                   Y_PLATFORM_CPU_CYCLES_PER_SECOND / g_boot_busy_us);
    snprintf(
        lines[1].value, size, "prompt in %llu.%03llus busy (%lu.%lu%% of 8088)",
        (unsigned long long)(g_boot_busy_us / 1000000),
        (unsigned long long)((g_boot_busy_us / 1000) % 1000),
        (unsigned long)(permille / 10), (unsigned long)(permille % 10));
  } else {
    snprintf(
        lines[1].value, size, "%s", BootWatcherStageName(g_boot_watcher.stage));
  }

  const uint32_t cpu_mhz_x100 =
      (PacerEffectiveCPUHz(&g_pacer, &g_platform) + 5000) / 10000;
  snprintf(
      lines[2].value, size, "%s (%lu.%02luMHz)",
      VMConfigSpeedLabel(g_speed_mode), (unsigned long)(cpu_mhz_x100 / 100),
      (unsigned long)(cpu_mhz_x100 % 100));

  const uint64_t real_ds = PacerElapsedUs(&g_pacer, NowUs()) / 100000;
  const uint64_t guest_ds = GuestClockMs() / 100;
  snprintf(
      lines[3].value, size, "guest %llu.%llus, real %llu.%llus",
      (unsigned long long)(guest_ds / 10), (unsigned long long)(guest_ds % 10),
      (unsigned long long)(real_ds / 10), (unsigned long long)(real_ds % 10));

  const DisplayStats display = DisplayGetStats();
  snprintf(
      lines[4].value, size, "%s, %s, %lu frames (%lu late)",
      VMConfigVideoAdapterLabel(VideoAdapter()), Font4x9Name(g_font),
      (unsigned long)display.num_frames_drawn,
      (unsigned long)display.num_frames_late);

  const DiskImage* const fd1 = FloppyDrivesGetImage(&g_floppies, kFloppyDriveA);
  const DiskImage* const fd2 = FloppyDrivesGetImage(&g_floppies, kFloppyDriveB);
  size_t flen = 0;
  if (g_floppies.is_built_in) {
    flen += Filled(snprintf(lines[5].value, size, "FD1: built in  "), size);
  } else if (fd1->status != kDiskImageEjected) {
    flen += FormatDriveSummary(lines[5].value + flen, size - flen, "FD1:", fd1);
  }
  if (fd2->status != kDiskImageEjected) {
    flen += FormatDriveSummary(lines[5].value + flen, size - flen, "FD2:", fd2);
  }
  if (flen == 0) {
    snprintf(lines[5].value, size, "none");
  }

  const DiskImage* const hd1 = HardDiskDrivesGetImage(&g_harddisks, kHardDisk1);
  const DiskImage* const hd2 = HardDiskDrivesGetImage(&g_harddisks, kHardDisk2);
  size_t hlen = 0;
  if (hd1->status != kDiskImageEjected) {
    char label[16];
    if (hd1->status == kDiskImageOpen) {
      const uint32_t size_mb = (hd1->size + 512u * 1024u) / (1024u * 1024u);
      snprintf(label, sizeof(label), "HD1 %luMB:", (unsigned long)size_mb);
    } else {
      snprintf(label, sizeof(label), "HD1:");
    }
    hlen += FormatDriveSummary(lines[6].value + hlen, size - hlen, label, hd1);
  }
  if (hd2->status != kDiskImageEjected) {
    char label[16];
    if (hd2->status == kDiskImageOpen) {
      const uint32_t size_mb = (hd2->size + 512u * 1024u) / (1024u * 1024u);
      snprintf(label, sizeof(label), "HD2 %luMB:", (unsigned long)size_mb);
    } else {
      snprintf(label, sizeof(label), "HD2:");
    }
    hlen += FormatDriveSummary(lines[6].value + hlen, size - hlen, label, hd2);
  }
  if (hlen == 0) {
    snprintf(lines[6].value, size, "none");
  }
}

static bool IsBoxResized(const DisplayBox* box) {
  return g_box_shown.is_drawn &&
         (box->columns != g_box_shown.columns || box->rows != g_box_shown.rows);
}

static Y_NOINLINE void TickMenu(void) {
  if (!ScreenStackTick(&g_screen_stack)) {
    RUNTIME_ERROR("menu_stack_overflow");
    ScreenStackHide(&g_screen_stack);
  }
  if (!ScreenStackIsOpen(&g_screen_stack)) {
    CloseMenu();
  }
}

static Y_NOINLINE void DrawMenu(void) {
  DisplayBox* box = DisplayBeginBox();
  if (box == NULL) {
    return;
  }
  if (ScreenStackDraw(&g_screen_stack, box)) {
    g_is_box_pending = true;
  }
  if (!g_is_box_pending || (IsBoxResized(box) && !RedrawGuest())) {
    return;
  }
  DisplayEndBox();
  g_box_shown.columns = box->columns;
  g_box_shown.rows = box->rows;
  g_box_shown.is_drawn = true;
  g_is_box_pending = false;
}

// ============================================================================
// Commands
// ============================================================================

static void ReplyDiskImage(
    const DebugCommand* command, const char* group, const DiskImage* image) {
  const DiskImageStats* stats = &image->stats;
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, group,
      Y_LOG_STRING("image", DiskImageDescribeStatus(image->status)),
      Y_LOG_STRING("path", image->path != NULL ? image->path : ""),
      Y_LOG_BOOL("fast_seek", image->uses_fast_seek),
      Y_LOG_UINT("reads", stats->num_sector_reads),
      Y_LOG_UINT("writes", stats->num_sector_writes),
      Y_LOG_UINT("errors", stats->num_errors),
      Y_LOG_UINT("read_us", stats->read_us),
      Y_LOG_UINT("write_us", stats->write_us));
}

static Y_NOINLINE void ReplyHardDiskImage(
    const DebugCommand* command, const char* group, const DiskImage* image,
    const YHDCDriveGeometry* geometry) {
  const DiskImageStats* stats = &image->stats;
  char chs[16] = "";
  if (image->status == kDiskImageOpen) {
    snprintf(
        chs, sizeof(chs), "%ux%ux%u", (unsigned)geometry->num_cylinders,
        (unsigned)geometry->num_heads,
        (unsigned)geometry->num_sectors_per_track);
  }
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, group,
      Y_LOG_STRING("image", DiskImageDescribeStatus(image->status)),
      Y_LOG_STRING("path", image->path != NULL ? image->path : ""),
      Y_LOG_UINT("bytes", image->status == kDiskImageOpen ? image->size : 0),
      Y_LOG_STRING("chs", chs), Y_LOG_BOOL("fast_seek", image->uses_fast_seek),
      Y_LOG_UINT("reads", stats->num_sector_reads),
      Y_LOG_UINT("writes", stats->num_sector_writes),
      Y_LOG_UINT("errors", stats->num_errors),
      Y_LOG_UINT("read_us", stats->read_us),
      Y_LOG_UINT("write_us", stats->write_us));
}

static Y_NOINLINE void ReportSystemAndPeripherals(const DebugCommand* command) {
  DebugCommandReportSystem(&g_runtime_logger, command);
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "boot",
      Y_LOG_STRING("stage", BootWatcherStageName(g_boot_watcher.stage)),
      Y_LOG_UINT("instructions", g_boot_instructions),
      Y_LOG_UINT("cycles", g_boot_cycles),
      Y_LOG_UINT("busy_us", g_boot_busy_us));
  const DisplayStats display = DisplayGetStats();
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "display",
      Y_LOG_STRING("video_adapter", VMConfigVideoAdapterName(VideoAdapter())),
      Y_LOG_BOOL("on", DisplayPowerIsOn()),
      Y_LOG_UINT("timeout_s", DisplayPowerGetTimeout()),
      Y_LOG_STRING("font", Font4x9Name(g_font)),
      Y_LOG_UINT("blanks", display.num_blanks),
      Y_LOG_UINT("frames", display.num_frames_drawn),
      Y_LOG_UINT("late", display.num_frames_late),
      Y_LOG_UINT("render_us", display.render_us),
      Y_LOG_UINT("send_us", display.send_us),
      Y_LOG_UINT("rows_sent", display.num_rows_sent));
  DebugCommandReportPeripherals(
      &g_runtime_logger, command, StatusBarGetBattery());
}

static Y_NOINLINE void ReportDrivesAndVM(const DebugCommand* command) {
  DebugCommandReportSdcard(&g_runtime_logger, command, true);
  ReplyDiskImage(
      command, "fd1", FloppyDrivesGetImage(&g_floppies, kFloppyDriveA));
  ReplyDiskImage(
      command, "fd2", FloppyDrivesGetImage(&g_floppies, kFloppyDriveB));
  ReplyHardDiskImage(
      command, "hd1", HardDiskDrivesGetImage(&g_harddisks, kHardDisk1),
      HardDiskDrivesGetGeometry(&g_harddisks, kHardDisk1));
  ReplyHardDiskImage(
      command, "hd2", HardDiskDrivesGetImage(&g_harddisks, kHardDisk2),
      HardDiskDrivesGetGeometry(&g_harddisks, kHardDisk2));
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "vm",
      Y_LOG_STRING("name", g_has_vm ? g_vm->entry.name : ""),
      Y_LOG_UINT("vms", g_vms != NULL ? g_vms->num_vms : 0),
      Y_LOG_UINT("memory_kb", g_guest_ram_size / 1024),
      Y_LOG_STRING("speed", VMConfigSpeedName(g_speed_mode)));
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "menu",
      Y_LOG_BOOL("open", ScreenStackIsOpen(&g_screen_stack)),
      Y_LOG_STRING("page", ScreenStackPageName(&g_screen_stack)));
}

static Y_NOINLINE void ReportPacing(const DebugCommand* command) {
  const uint32_t target_x100 =
      g_speed_mode == kVMSpeedMax ? g_pacer.target_x100 : kPacerMinRatioX100;
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "speed",
      Y_LOG_STRING("mode", VMConfigSpeedName(g_speed_mode)),
      Y_LOG_UINT("cycles_per_pit_tick", g_platform.cycles_per_pit_tick),
      Y_LOG_UINT("target_x100", target_x100),
      Y_LOG_UINT("cpu_hz", PacerEffectiveCPUHz(&g_pacer, &g_platform)),
      Y_LOG_UINT("cycles", g_pacer.cycles));
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "pacing",
      Y_LOG_UINT("real_us", PacerElapsedUs(&g_pacer, NowUs())),
      Y_LOG_UINT("busy_us", BusyUs()),
      Y_LOG_UINT("waited_us", g_pacer.waited_us),
      Y_LOG_UINT("dropped_us", g_pacer.dropped_us),
      Y_LOG_UINT("command_us", g_command_us),
      Y_LOG_UINT("paused_us", PacerPausedUs(&g_pacer, NowUs())),
      Y_LOG_UINT("cycles", g_pacer.cycles),
      Y_LOG_UINT("instructions", g_pacer.instructions));
}

static void RunReport(const DebugCommand* command) {
  ReportSystemAndPeripherals(command);
  ReportDrivesAndVM(command);
  ReportPacing(command);
  DebugCommandReplyOk(&g_runtime_logger, command);
}

static void RunCommand(const DebugCommand* command) {
  if (DebugCommandIs(command, "report")) {
    RunReport(command);
  } else if (DebugCommandIs(command, "screen")) {
    DebugCommandRunScreen(&g_runtime_logger, command, &g_platform.video);
  } else {
    DebugCommandRunCommon(&g_runtime_logger, command);
  }
}

static void TakeCommands(void) {
  const int64_t start_us = esp_timer_get_time();
  bool did_run = false;
  DebugCommand command;
  while (DebugCommandPoll(&g_runtime_logger, &command)) {
    RunCommand(&command);
    did_run = true;
  }
  if (did_run) {
    g_command_us += (uint64_t)(esp_timer_get_time() - start_us);
  }
}

// ============================================================================
// The task
// ============================================================================

static void EmulatorTask(void* argument) {
  (void)argument;
  if (!StartMachine(g_font)) {
    // Nothing to run. The display and console carry on, so the log says why.
    vTaskDelete(NULL);
  }
  BootWatcherInit(&g_boot_watcher);
  const int64_t start_us = esp_timer_get_time();
  PacerInit(
      &g_pacer, &g_platform, (uint64_t)start_us, g_speed_mode == kVMSpeedMax);
  DisplayPowerResetTimer();
  uint64_t next_frame = kCyclesPerFrame;
  uint64_t next_status = 0;
  for (;;) {
    const uint64_t iter_start_us = NowUs();
    const uint64_t cmd_start_us = g_command_us;
    TakeCommands();
    TakeKeys();
    StatusBarPollBattery();
    if (ScreenStackIsOpen(&g_screen_stack)) {
      TickMenu();
      if (ScreenStackIsOpen(&g_screen_stack) && DisplayPowerIsOn()) {
        DrawMenu();
        if (esp_timer_get_time() >= g_next_paused_status_us) {
          g_next_paused_status_us = esp_timer_get_time() + kPausedStatusUs;
          SendStatus();
        }
      }
      vTaskDelay(pdMS_TO_TICKS(kPausedPollMs));
      continue;
    }
    uint32_t batch_cycles = 0;
    PacerRunBatch(&g_pacer, &g_platform, &batch_cycles);
    // Nothing is drawn while the panel is off: what changes waits in the
    // live state, and the first frame after it comes on draws it.
    if (g_pacer.guest_cycles >= next_frame) {
      do {
        next_frame += kCyclesPerFrame;
      } while (next_frame <= g_pacer.guest_cycles);
      if (DisplayPowerIsOn()) {
        DisplaySendFrame(&g_platform.video);
      }
    }
    if (g_pacer.guest_cycles >= next_status) {
      do {
        next_status += kCyclesPerStatus;
      } while (next_status <= g_pacer.guest_cycles);
      if (DisplayPowerIsOn()) {
        SendStatus();
      }
    }
    if (!BootWatcherIsOver(&g_boot_watcher)) {
      PollBoot();
    }
    if (g_speed_mode == kVMSpeedMax && batch_cycles > 0) {
      const uint64_t iter_elapsed_us = NowUs() - iter_start_us;
      const uint64_t iter_cmd_us = g_command_us - cmd_start_us;
      const uint64_t iter_busy_us =
          iter_elapsed_us > iter_cmd_us ? iter_elapsed_us - iter_cmd_us : 0;
      PacerSpeedChange change;
      if (PacerUpdateMaxSpeed(
              &g_pacer, &g_platform, batch_cycles, iter_busy_us, &change)) {
        LogSpeedChange(&change);
      }
    }
    PaceToRealTime();
  }
}

void EmulatorStart(const Settings* settings, const VMList* vms, VMConfig* vm) {
  g_vms = vms;
  g_vm = vm;
  g_has_vm = vm != NULL;
  g_speed_mode = g_has_vm ? vm->speed : kVMSpeed1x;
  g_settings = *settings;
  g_font = settings->font;
  OpenDrives();
  static StaticTask_t task;
  static StackType_t stack[kTaskStackSize];
  xTaskCreateStaticPinnedToCore(
      EmulatorTask, "emulator", kTaskStackSize, NULL, configMAX_PRIORITIES - 2,
      stack, &task, kTaskCore);
}
