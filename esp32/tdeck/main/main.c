// The yax86 runtime for the LilyGO T-Deck Plus (#215): an IBM PC/XT booting a
// VM from `yax86/vm` on the SD card (or the MS-DOS 3.30 floppy in flash when
// none is present), on the panel in 80 columns of a 4x9 font, typed on the
// T-Deck's keyboard and trackball, and driven over USB by tools/debug.ts with
// the shared debug protocol.
//
// The emulator runs on the second core; the display, the keyboard and the
// speaker run on the first, with the USB console's interrupt.

#include "battery.h"
#include "board.h"
#include "console.h"
#include "display.h"
#include "display_power.h"
#include "driver/gpio.h"
#include "emulator.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "keyboard.h"
#include "launcher.h"
#include "sdcard.h"
#include "settings.h"
#include "shared/ui/browser_screen_fatfs.h"
#include "shared/ui/ui_hints.h"
#include "shared/vm/vm_config.h"
#include "shared/vm/vm_list_fatfs.h"
#include "speaker.h"

enum {
  // How long the peripherals take to come up once powered: the keyboard
  // controller is an ESP32-C3 of its own, booting.
  kPowerOnSettleMs = 500,
};

// Kept in PSRAM off the startup task's stack and out of scarce internal DRAM.
// Shared between launcher mode (Manage VMs) and emulator mode (floppy menu).
EXT_RAM_BSS_ATTR static VMList g_vms;
EXT_RAM_BSS_ATTR static VMConfig g_vm;
EXT_RAM_BSS_ATTR static FileBrowser g_file_browser;
EXT_RAM_BSS_ATTR static UIHints g_ui_hints;

static const UIKeyNames kTDeckKeyNames = {
    .select = "Click/Enter",
    .confirm = "Enter",
    .back = "Bksp",
    .cancel = "$+Click",
    .erase = "Bksp",
    .up = "Bksp",
    .dismiss = "Click/Bksp",
};

static bool IsCardMountedForBrowser(void) {
  SdcardWaitReadTest();
  return SdcardGetInfo().is_fatfs_mounted;
}

static void PowerOn(void) {
  static const uint8_t kHighPins[] = {
      kBoardPowerOnPin, kBoardSdCsPin, kBoardRadioCsPin};
  for (size_t i = 0; i < sizeof(kHighPins); ++i) {
    gpio_set_direction(kHighPins[i], GPIO_MODE_OUTPUT);
    gpio_set_level(kHighPins[i], 1);
  }
  vTaskDelay(pdMS_TO_TICKS(kPowerOnSettleMs));
}

void app_main(void) {
  ConsoleInit();
  PowerOn();
  DisplayStart(kFont4x9Default);
  // After the display, which brings up the SPI bus the card shares.
  const SdcardInfo sd = SdcardStart();
  UIHintsSetKeyNames(&kTDeckKeyNames, &g_ui_hints);
  BrowserScreenSetStorage(&g_file_browser, IsCardMountedForBrowser);
  Settings settings;
  char settings_problem[kConfigFileProblemLength + 1];
  const bool were_settings_read = SettingsRead(&settings, settings_problem);
  DisplayPowerApplySettings(&settings);
  DisplaySetFont(settings.font);
  if (settings.has_display_backlight) {
    DisplaySetBacklight(settings.display_backlight);
  }
  const bool is_speaker_ok = SpeakerStart();
  SpeakerSetVolume(settings.volume);
  const bool is_battery_ok = BatteryInit();
  KeyboardStart();
  if (settings.has_keyboard_backlight) {
    KeyboardSetBacklight(settings.keyboard_backlight);
  }
  const bool has_vm = LauncherRun(
      &sd, &g_vms, &settings, were_settings_read, settings_problem, &g_vm);
  STARTUP_INFO(
      "start", Y_LOG_STRING("font", Font4x9Name(settings.font)),
      Y_LOG_UINT("display_timeout", settings.display_timeout),
      Y_LOG_STRING("sdcard", SdcardStateName(sd.state)),
      Y_LOG_UINT("vms", g_vms.num_vms),
      Y_LOG_STRING("vm", has_vm ? g_vm.entry.name : ""),
      Y_LOG_BOOL("speaker", is_speaker_ok),
      Y_LOG_BOOL("battery", is_battery_ok));
  // When no VM is using the card, run the 1MB read test while the boot draws
  // on the shared SPI bus; mark it active before spawning the emulator so any
  // menu card access waits until it finishes.
  if (!has_vm) {
    SdcardBeginReadTest();
  }
  EmulatorStart(&settings, &g_vms, has_vm ? &g_vm : NULL);
  if (!has_vm) {
    SdcardRunReadTest();
  }
}
