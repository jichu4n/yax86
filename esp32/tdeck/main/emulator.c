#include "emulator.h"

#include <stdio.h>

#include "battery.h"
#include "console.h"
#include "core/platform.h"
#include "core/video.h"
#include "display.h"
#include "emulator_menu_screen.h"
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
#include "sdcard.h"
#include "sdkconfig.h"
#include "shared/boot/boot_watcher.h"
#include "shared/debug/debug_protocol.h"
#include "shared/disk/floppy_fatfs.h"
#include "shared/disk/harddisk_fatfs.h"
#include "shared/fs/fs_path.h"
#include "shared/pacing/pacer.h"
#include "shared/ui/browser_screen_fatfs.h"
#include "shared/ui/screen.h"
#include "shared/vm/vm_config_fatfs.h"
#include "speaker.h"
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

  // How often the battery is read, in real time: its voltage moves slowly,
  // and each read is a few hundred microseconds on the emulator's core.
  kBatteryReadUs = 10 * 1000 * 1000,

  // Status row columns reserved for the machine summary (1..19), before the
  // layer keys start at column 21, and for menu hints or brief notifications
  // (1..69), before the battery starts at column 70.
  kStatusMachineEndColumn = 20,
  kStatusHintEndColumn = 70,
  // How long a status-row notification message stays visible after an action.
  kStatusMessageUs = 4 * 1000 * 1000,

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

static const VMList* g_vms;
static VMConfig* g_vm;
static bool g_has_vm;
static VMSpeed g_speed_mode;
static uint32_t g_guest_ram_size = kGuestRAMSize;

static FloppyDrives g_floppies;
static HardDiskDrives g_harddisks;

static BootWatcher g_boot_watcher;
static uint64_t g_boot_instructions;
static uint64_t g_boot_cycles;
static uint64_t g_boot_busy_us;

static DebugCommandReader g_command_reader;

static Pacer g_pacer;
static uint64_t g_command_us;

// The panel's power, and the keys whose press woke it. A waking press is
// swallowed, with its repeats and release, so waking never types into a
// screen nobody could see; a release of a key held from before the panel went
// off still reaches the guest.
static Font4x9 g_font = kFont4x9Default;
static uint16_t g_display_timeout_s = kSettingsDefaultDisplayTimeout;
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

// In-VM menu state and hotkey tracking.
typedef struct BoxShown {
  uint8_t columns;
  uint8_t rows;
  bool is_drawn;
} BoxShown;

static ScreenStack g_screen_stack;
static EmulatorMenuExit g_menu_exit;
static EmulatorMenuConfig g_menu_config;
EXT_RAM_BSS_ATTR static FileBrowser g_file_browser;
EXT_RAM_BSS_ATTR static StatusScreenLine g_status_lines[kStatusScreenNumLines];
static StatusScreenConfig g_status_config;
static BoxShown g_box_shown;
static bool g_is_box_pending;
static bool g_is_left_shift_held;
static bool g_is_right_shift_held;
static bool g_is_dollar_held;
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

static void SetDisplayOn(bool is_on) {
  g_is_display_on = is_on;
  DisplaySetPower(is_on);
  KeyboardSetBacklight(is_on ? g_keyboard_backlight : 0);
  RUNTIME_INFO(is_on ? "display_on" : "display_off");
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

static const char* const kFloppyLogNames[kNumFloppyDrives] = {
    [kFloppyDriveA] = "fd1",
    [kFloppyDriveB] = "fd2",
};

static void SaveFloppy(FloppyDrive drive) {
  if (!g_has_vm) {
    return;
  }
  const DiskImage* image = FloppyDrivesGetImage(&g_floppies, drive);
  const char* path = image->status == kDiskImageOpen ? image->path : "";
  char problem[kVMProblemLength + 1];
  if (!VMConfigFatFsSaveDrive(g_vm, kVMDriveFD1 + drive, path, problem)) {
    char message[kDisplayColumns + 1];
    snprintf(
        message, sizeof(message), "Could not save %s: %.45s",
        kVMDriveLabels[drive], problem);
    PostStatusMessage(message);
    RUNTIME_WARN(
        "drive_not_saved", Y_LOG_STRING("drive", kFloppyLogNames[drive]),
        Y_LOG_STRING("problem", problem));
    return;
  }
  FSCopyPath(path, g_vm->drives[kVMDriveFD1 + drive]);
}

static void EjectFloppy(Y_UNUSED void* context, FloppyDrive drive) {
  SdcardWaitReadTest();
  FloppyDrivesEject(&g_floppies, &g_platform.fdc, drive);
  char message[kDisplayColumns + 1];
  snprintf(
      message, sizeof(message), "Ejected the disk from %s",
      kVMDriveLabels[drive]);
  PostStatusMessage(message);
  RUNTIME_INFO("ejected", Y_LOG_STRING("drive", kFloppyLogNames[drive]));
  SaveFloppy(drive);
}

static void InsertFloppy(
    Y_UNUSED void* context, FloppyDrive drive, const char* path) {
  SdcardWaitReadTest();
  char name[kDiskImageNameLength + 1];
  DiskImageName(path, name);
  char message[kDisplayColumns + 1];
  const FloppyDrive holding = FloppyDrivesDriveHolding(&g_floppies, path);
  if (holding != kNumFloppyDrives) {
    snprintf(
        message, sizeof(message), "%s is already in %s", name,
        kVMDriveLabels[holding]);
    PostStatusMessage(message);
    RUNTIME_WARN(
        "insert_failed", Y_LOG_STRING("drive", kFloppyLogNames[drive]),
        Y_LOG_STRING("path", path), Y_LOG_STRING("error", "in_other_drive"));
    return;
  }
  const DiskImageStatus status = FloppyDrivesInsertImage(
      &g_floppies, &g_platform.fdc, drive, path, CardStatus());
  if (status == kDiskImageOpen) {
    snprintf(
        message, sizeof(message), "Inserted %s in %s", name,
        kVMDriveLabels[drive]);
    RUNTIME_INFO(
        "inserted", Y_LOG_STRING("drive", kFloppyLogNames[drive]),
        Y_LOG_STRING("path", path));
  } else {
    snprintf(
        message, sizeof(message), "Could not insert %s: %s", name,
        DiskImageDescribeStatus(status));
    RUNTIME_WARN(
        "insert_failed", Y_LOG_STRING("drive", kFloppyLogNames[drive]),
        Y_LOG_STRING("path", path),
        Y_LOG_STRING("error", DiskImageDescribeStatus(status)));
  }
  PostStatusMessage(message);
  // The drive is empty after an insert that failed.
  SaveFloppy(drive);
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

static void FlushDisksAndRestart(void) {
  for (uint8_t drive = 0; drive < kNumFloppyDrives; ++drive) {
    DiskImageClose(&g_floppies.images[drive]);
  }
  for (uint8_t drive = 0; drive < kNumHardDisks; ++drive) {
    DiskImageClose(&g_harddisks.images[drive]);
  }
  RUNTIME_INFO("reset");
  esp_restart();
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
  g_box_shown.is_drawn = false;
  g_is_box_pending = false;
  g_status_config = (StatusScreenConfig){
      .lines = g_status_lines,
      .describe = DescribeStatus,
      .now_us = NowUs,
      .hint = "Click/Bksp=Back",
  };
  g_menu_config = (EmulatorMenuConfig){
      .num_floppy_drives =
          g_has_vm && !g_vm->is_present[kVMDriveFD2] ? 1 : kNumFloppyDrives,
      .floppy =
          {
              .context = NULL,
              .floppy_image = GetFloppyImage,
              .insert_floppy = InsertFloppy,
              .eject_floppy = EjectFloppy,
          },
      .speed = &g_speed_mode,
      .set_speed = SetSpeedMode,
      .status = &g_status_config,
      .exit = &g_menu_exit,
  };
  g_status_message_until_us = 0;
  if (!ScreenStackShow(
          &g_screen_stack, EmulatorMenuScreenOpen(&g_menu_config))) {
    RUNTIME_ERROR("menu_open_failed");
    PacerResume(&g_pacer, &g_platform, NowUs());
    return;
  }
  g_next_paused_status_us = 0;
  RUNTIME_INFO("menu_opened");
}

static void CloseMenu(void) {
  if (g_menu_exit == kEmulatorMenuExitReset) {
    FlushDisksAndRestart();
  }
  if (g_is_left_shift_held) {
    g_swallowed_releases |= 1ull << kKeyLeftShift;
  }
  if (g_is_right_shift_held) {
    g_swallowed_releases |= 1ull << kKeyRightShift;
  }
  PacerResume(&g_pacer, &g_platform, NowUs());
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
  if (event.key == kKeyDollar) {
    g_is_dollar_held = event.is_pressed;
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
                 &g_screen_stack, KeymapToUIKey(event, g_is_dollar_held))) {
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
  if (g_is_display_on && g_display_timeout_s > 0 &&
      esp_timer_get_time() - g_last_key_us >
          (int64_t)g_display_timeout_s * 1000000) {
    SetDisplayOn(false);
  }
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

static uint8_t PutTextBounded(
    DisplayTextRow* row, uint8_t column, uint8_t end_column, const char* text,
    uint8_t attr) {
  for (; *text != '\0' && column < end_column; ++text, ++column) {
    row->chars[column] = (uint8_t)*text;
    row->attrs[column] = attr;
  }
  return column;
}

static uint8_t PutText(
    DisplayTextRow* row, uint8_t column, const char* text, uint8_t attr) {
  return PutTextBounded(row, column, kDisplayColumns, text, attr);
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

// The status row: the machine, columns 1 to 19; the layer keys and modifiers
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
  if (esp_timer_get_time() < g_status_message_until_us) {
    PutTextBounded(row, 1, kStatusHintEndColumn, g_status_message, kAttrBright);
    PutBattery(row, 70);
    DisplayEndStatus();
    return;
  }
  if (ScreenStackIsOpen(&g_screen_stack)) {
    PutTextBounded(
        row, 1, kStatusHintEndColumn, ScreenStackHint(&g_screen_stack),
        kAttrNormal);
    PutBattery(row, 70);
    DisplayEndStatus();
    return;
  }
  const char* label = g_has_vm ? g_vm->entry.name : "yax86";
  uint8_t column =
      PutTextBounded(row, 1, kStatusMachineEndColumn, label, kAttrBright);
  char summary[20];
  snprintf(
      summary, sizeof(summary), "%uK %s%s", (unsigned)(g_guest_ram_size / 1024),
      VMConfigVideoAdapterLabel(VideoAdapter()), g_has_vm ? "" : " FD1");
  PutTextBounded(
      row, (uint8_t)(column + 1), kStatusMachineEndColumn, summary,
      kAttrNormal);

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
    hlen += FormatDriveSummary(lines[6].value + hlen, size - hlen, "HD1:", hd1);
  }
  if (hd2->status != kDiskImageEjected) {
    hlen += FormatDriveSummary(lines[6].value + hlen, size - hlen, "HD2:", hd2);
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

static Y_NOINLINE void ReportSystemAndPeripherals(const DebugCommand* command) {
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
      Y_LOG_STRING("stage", BootWatcherStageName(g_boot_watcher.stage)),
      Y_LOG_UINT("instructions", g_boot_instructions),
      Y_LOG_UINT("cycles", g_boot_cycles),
      Y_LOG_UINT("busy_us", g_boot_busy_us));
  const DisplayStats display = DisplayGetStats();
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "display",
      Y_LOG_STRING("video_adapter", VMConfigVideoAdapterName(VideoAdapter())),
      Y_LOG_BOOL("on", g_is_display_on),
      Y_LOG_UINT("timeout_s", g_display_timeout_s),
      Y_LOG_STRING("font", Font4x9Name(g_font)),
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
}

static Y_NOINLINE void ReportDrivesAndVM(const DebugCommand* command) {
  const SdcardInfo sd = SdcardGetInfo();
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "sdcard",
      Y_LOG_STRING("state", SdcardStateName(sd.state)),
      Y_LOG_STRING("name", sd.name), Y_LOG_BOOL("sdhc", sd.is_sdhc),
      Y_LOG_UINT("sectors", sd.num_sectors),
      Y_LOG_UINT("clock_khz", sd.clock_khz),
      Y_LOG_BOOL("boot_signature", sd.has_boot_signature),
      Y_LOG_BOOL("fatfs", sd.is_fatfs_mounted),
      Y_LOG_UINT("root_entries", sd.num_root_entries),
      Y_LOG_UINT("test_bytes", kSdcardTestBytes),
      Y_LOG_UINT("test_read_us", sd.test_read_us),
      Y_LOG_UINT("test_frames_drawn", sd.test_frames_drawn));
  ReplyDiskImage(
      command, "fd1", FloppyDrivesGetImage(&g_floppies, kFloppyDriveA));
  ReplyDiskImage(
      command, "fd2", FloppyDrivesGetImage(&g_floppies, kFloppyDriveB));
  ReplyDiskImage(
      command, "hd1", HardDiskDrivesGetImage(&g_harddisks, kHardDisk1));
  ReplyDiskImage(
      command, "hd2", HardDiskDrivesGetImage(&g_harddisks, kHardDisk2));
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
  g_last_key_us = start_us;
  uint64_t next_frame = kCyclesPerFrame;
  uint64_t next_status = 0;
  for (;;) {
    const uint64_t iter_start_us = NowUs();
    const uint64_t cmd_start_us = g_command_us;
    TakeCommands();
    TakeKeys();
    if (esp_timer_get_time() >= g_next_battery_us) {
      g_next_battery_us = esp_timer_get_time() + kBatteryReadUs;
      g_battery = BatteryRead();
    }
    if (ScreenStackIsOpen(&g_screen_stack)) {
      TickMenu();
      if (ScreenStackIsOpen(&g_screen_stack) && g_is_display_on) {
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
      if (g_is_display_on) {
        DisplaySendFrame(&g_platform.video);
      }
    }
    if (g_pacer.guest_cycles >= next_status) {
      do {
        next_status += kCyclesPerStatus;
      } while (next_status <= g_pacer.guest_cycles);
      if (g_is_display_on) {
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
  g_font = settings->font;
  g_display_timeout_s = settings->display_timeout;
  g_display_backlight = settings->display_backlight;
  g_keyboard_backlight = settings->keyboard_backlight;
  BrowserScreenSetStorage(&g_file_browser, IsCardMountedForMenu);
  OpenDrives();
  static StaticTask_t task;
  static StackType_t stack[kTaskStackSize];
  xTaskCreateStaticPinnedToCore(
      EmulatorTask, "emulator", kTaskStackSize, NULL, configMAX_PRIORITIES - 2,
      stack, &task, kTaskCore);
}
