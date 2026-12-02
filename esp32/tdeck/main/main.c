// The yax86 runtime for the LilyGO T-Deck Plus (#215): an IBM PC/XT booting
// MS-DOS 3.30 from the floppy in flash, on the panel in 80 columns of a 4x9
// font, typed on the T-Deck's keyboard and trackball, and driven over USB by
// pico/picocalc/debug.ts with the PicoCalc's debug commands.
//
// The emulator runs on the second core; the display and the keyboard run on
// the first, with the USB console's interrupt.

#include "board.h"
#include "console.h"
#include "display.h"
#include "driver/gpio.h"
#include "emulator.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "keyboard.h"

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
  KeyboardStart();
  RUNTIME_INFO("start", Y_LOG_STRING("font", Font4x9Name(kFont4x9Default)));
  EmulatorStart(kFont4x9Default);
}
