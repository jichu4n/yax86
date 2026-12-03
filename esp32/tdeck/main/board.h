// The LilyGO T-Deck Plus's wiring, from LilyGO's examples/UnitTest/utilities.h
// and Meshtastic's T-Deck variant, and checked on the device (#215).
#ifndef YAX86_TDECK_BOARD_H
#define YAX86_TDECK_BOARD_H

enum {
  // Driven high to power the peripherals: the LCD, the keyboard controller,
  // the SD card and the radio. First thing at startup.
  kBoardPowerOnPin = 10,

  // The ST7789, 240x320 portrait, drawn landscape. Its data-out is not wired
  // to MISO - a read answers 0xFF - so it cannot be read back.
  kBoardLcdSckPin = 40,
  kBoardLcdMosiPin = 41,
  kBoardLcdMisoPin = 38,
  kBoardLcdCsPin = 12,
  kBoardLcdDcPin = 11,
  // The backlight's driver takes one of 16 levels by counting pulses on this
  // pin, as LilyGO's examples/UnitTest drives it - see lcd.c.
  kBoardLcdBacklightPin = 42,

  // Also on the LCD's SPI bus: the SD card, which takes turns with the LCD,
  // and the radio, unused, whose chip select is held high so that it stays
  // off the bus rather than driving MISO.
  kBoardSdCsPin = 39,
  kBoardRadioCsPin = 9,

  // The ESP32-C3 keyboard controller, and the GT911 touch controller (0x5D)
  // and one other device (0x40) besides, on I2C.
  kBoardI2cSdaPin = 18,
  kBoardI2cSclPin = 8,
  kBoardKeyboardAddress = 0x55,

  // The speaker's MAX98357A amplifier, on I2S, with no enable pin.
  kBoardSpeakerBckPin = 7,
  kBoardSpeakerWsPin = 5,
  kBoardSpeakerDoutPin = 6,

  // The battery, through a divider, on an ADC pin.
  kBoardBatteryPin = 4,

  // The trackball: a pulse per step on each direction's pin, and its click,
  // which is also the boot strap.
  kBoardTrackballUpPin = 3,
  kBoardTrackballDownPin = 15,
  kBoardTrackballLeftPin = 1,
  kBoardTrackballRightPin = 2,
  kBoardTrackballClickPin = 0,
};

#endif  // YAX86_TDECK_BOARD_H
