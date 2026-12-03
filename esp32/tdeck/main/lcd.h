// The ST7789 panel, landscape, over SPI with DMA through esp_lcd.
#ifndef YAX86_TDECK_LCD_H
#define YAX86_TDECK_LCD_H

#include <stdbool.h>
#include <stdint.h>

enum {
  kLcdWidth = 320,
  kLcdHeight = 240,
};

// Bring the panel up, cleared to the given frame - kLcdWidth by kLcdHeight,
// black at startup - with its backlight on. The board's power and the other
// chip selects must already be set.
void LcdInit(const uint16_t* frame);

// Send rows [first_row, end_row) of a frame buffer kLcdWidth pixels wide,
// RGB565 high byte first, and wait until they are on the panel, so the rows
// can be changed again once this returns.
void LcdDrawRows(const uint16_t* frame, uint16_t first_row, uint16_t end_row);

enum {
  // The backlight's brightest level; 0 is off.
  kLcdMaxBacklight = 16,
};

// Turn the panel off - its backlight too, the panel asleep - or on again at
// the backlight level last set. It keeps its frame memory while asleep. Waits
// out the panel's sleep timing, about 100ms.
void LcdSetPower(bool is_on);

// Set the backlight, 1 to kLcdMaxBacklight, taking effect at once if the
// panel is on and when it next comes on if not.
void LcdSetBacklight(uint8_t level);

// A color as the panel takes it: RGB565, high byte first in memory.
static inline uint16_t LcdColor(uint8_t r, uint8_t g, uint8_t b) {
  const uint16_t rgb565 =
      (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
  return (uint16_t)((rgb565 >> 8) | (rgb565 << 8));
}

// The RGB565 value of a pixel as the panel takes it.
static inline uint16_t LcdColorToRGB565(uint16_t color) {
  return (uint16_t)((color >> 8) | (color << 8));
}

#endif  // YAX86_TDECK_LCD_H
