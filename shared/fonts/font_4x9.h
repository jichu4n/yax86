// 4x9 code page 437 fonts for 320x240 panels: 80 columns by 25 rows is
// 320x225, leaving one 9-row status row. Derived from the 4x10 fonts in
// font_4x10.c by generate-fonts.ts, which says how.
#ifndef YAX86_SHARED_FONTS_FONT_4X9_H
#define YAX86_SHARED_FONTS_FONT_4X9_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  kFont4x9Width = 4,
  kFont4x9Height = 9,
  kFont4x9NumGlyphs = 256,
};

typedef enum Font4x9 {
  kFont4x9Ymini = 0,
  kFont4x9Atari800,
  kFont4x9Miniwi,
  kFont4x9NumFonts,
  kFont4x9Default = kFont4x9Ymini,
} Font4x9;

// One byte per row, top to bottom, in the low four bits: bit 3 is the leftmost
// pixel, the layout the core's own fonts use.
typedef uint8_t Font4x9Table[kFont4x9NumGlyphs][kFont4x9Height];

const Font4x9Table* Font4x9Glyphs(Font4x9 font);

// The font's name, as a setting would name it.
const char* Font4x9Name(Font4x9 font);

// Find a font by its name in yax86.cfg, in any capitals.
bool Font4x9FromName(const char* name, Font4x9* font);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_FONTS_FONT_4X9_H
