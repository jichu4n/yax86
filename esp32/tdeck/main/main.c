// The yax86 runtime for the LilyGO T-Deck Plus (#215): an IBM PC/XT booting
// MS-DOS 3.30 from the floppy in flash, on the panel in 80 columns of a 4x9
// font, typed on the T-Deck's keyboard and trackball, and driven over USB by
// tools/debug.ts with the shared debug protocol.
//
// The emulator runs on the second core; the display, the keyboard and the
// speaker run on the first, with the USB console's interrupt.

#include "battery.h"
#include "board.h"
#include "console.h"
#include "display.h"
#include "driver/gpio.h"
#include "emulator.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "keyboard.h"
#include "sdcard.h"
#include "settings.h"
#include "speaker.h"

enum {
  // How long the peripherals take to come up once powered: the keyboard
  // controller is an ESP32-C3 of its own, booting.
  kPowerOnSettleMs = 500,
};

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
  Settings settings;
  char settings_problem[kConfigFileProblemLength + 1];
  SettingsRead(&settings, settings_problem);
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
      Y_LOG_BOOL("speaker", is_speaker_ok),
      Y_LOG_BOOL("battery", is_battery_ok));
  EmulatorStart(&settings);
  // Now that the boot is drawing on the bus the card shares.
  SdcardRunReadTest();
}
