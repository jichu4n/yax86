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
#include "driver/gpio.h"
#include "emulator.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "keyboard.h"
#include "sdcard.h"
#include "settings.h"
#include "shared/vm/vm_config_fatfs.h"
#include "shared/vm/vm_list_fatfs.h"
#include "speaker.h"

enum {
  // How long the peripherals take to come up once powered: the keyboard
  // controller is an ESP32-C3 of its own, booting.
  kPowerOnSettleMs = 500,
};

// Kept in PSRAM off the startup task's stack and out of scarce internal DRAM.
EXT_RAM_BSS_ATTR static VMList g_vms;
EXT_RAM_BSS_ATTR static VMConfig g_vm;

static void PowerOn(void) {
  static const uint8_t kHighPins[] = {
      kBoardPowerOnPin, kBoardSdCsPin, kBoardRadioCsPin};
  for (size_t i = 0; i < sizeof(kHighPins); ++i) {
    gpio_set_direction(kHighPins[i], GPIO_MODE_OUTPUT);
    gpio_set_level(kHighPins[i], 1);
  }
  vTaskDelay(pdMS_TO_TICKS(kPowerOnSettleMs));
}

static void LogIgnoredVMKey(const char* path, const char* key, void* context) {
  (void)context;
  STARTUP_WARN(
      "vm_config_key_ignored", Y_LOG_STRING("path", path),
      Y_LOG_STRING("key", key));
}

// Discover VMs on the mounted SD card and load the selected VM's vm.cfg
// (settings->boot_default if present, otherwise the first VM listed). Returns
// true if g_vm is populated and ready to boot.
static bool SelectVM(const SdcardInfo* sd, const Settings* settings) {
  g_vms.num_vms = 0;
  g_vms.is_truncated = false;
  if (!sd->is_fatfs_mounted) {
    return false;
  }
  VMListFatFsRead(&g_vms);
  if (g_vms.num_vms == 0) {
    return false;
  }
  uint8_t selected = 0;
  if (settings->boot_default[0] != '\0') {
    const uint8_t found = VMListFind(&g_vms, settings->boot_default);
    if (found < g_vms.num_vms) {
      selected = found;
    }
  }
  char problem[kVMProblemLength + 1];
  if (!VMConfigFatFsRead(
          &g_vms.vms[selected], &g_vm, LogIgnoredVMKey, NULL, problem)) {
    STARTUP_WARN(
        "vm_config_problem", Y_LOG_STRING("vm", g_vms.vms[selected].name),
        Y_LOG_STRING("problem", problem));
    return false;
  }
  return true;
}

void app_main(void) {
  ConsoleInit();
  PowerOn();
  DisplayStart(kFont4x9Default);
  // After the display, which brings up the SPI bus the card shares.
  const SdcardInfo sd = SdcardStart();
  Settings settings;
  char settings_problem[kConfigFileProblemLength + 1];
  SettingsRead(&settings, settings_problem);
  const bool has_vm = SelectVM(&sd, &settings);
  DisplaySetFont(settings.font);
  if (settings.has_display_backlight) {
    DisplaySetBacklight(settings.display_backlight);
  }
  const bool is_speaker_ok = SpeakerStart();
  const bool is_battery_ok = BatteryInit();
  KeyboardStart();
  if (settings.has_keyboard_backlight) {
    KeyboardSetBacklight(settings.keyboard_backlight);
  }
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
