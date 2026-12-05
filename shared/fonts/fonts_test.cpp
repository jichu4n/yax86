#include <gtest/gtest.h>

#include <cstdint>

#include "shared/fonts/font_4x10.h"
#include "shared/fonts/font_4x9.h"

namespace {

TEST(FontsTest, Font4x10MetadataAndLookup) {
  const struct {
    Font4x10 font;
    const char* name;
    const char* label;
  } kExpected[] = {
      {kFont4x10Ymini, "ymini", "Ymini"},
      {kFont4x10Atari800, "atari800", "Atari800"},
      {kFont4x10Miniwi, "miniwi", "Miniwi-8"},
      {kFont4x10Terminal, "terminal", "Terminal 4x6"},
      {kFont4x10DCA, "dca", "DCA 4x7"},
  };
  static_assert(
      sizeof(kExpected) / sizeof(kExpected[0]) == kFont4x10NumFonts,
      "Expected table must cover every Font4x10");

  for (const auto& entry : kExpected) {
    EXPECT_NE(Font4x10Glyphs(entry.font), nullptr);
    EXPECT_STREQ(Font4x10Name(entry.font), entry.name);
    EXPECT_STREQ(Font4x10Label(entry.font), entry.label);

    Font4x10 parsed = kFont4x10NumFonts;
    EXPECT_TRUE(Font4x10FromName(entry.name, &parsed));
    EXPECT_EQ(parsed, entry.font);
  }

  // Case-insensitive lookup and rejection of unknown/NULL names.
  Font4x10 parsed = kFont4x10Default;
  EXPECT_TRUE(Font4x10FromName("ATARI800", &parsed));
  EXPECT_EQ(parsed, kFont4x10Atari800);
  EXPECT_TRUE(Font4x10FromName("MiNiWi", &parsed));
  EXPECT_EQ(parsed, kFont4x10Miniwi);

  parsed = kFont4x10DCA;
  EXPECT_FALSE(Font4x10FromName("unknown", &parsed));
  EXPECT_FALSE(Font4x10FromName("", &parsed));
  EXPECT_FALSE(Font4x10FromName(nullptr, &parsed));
  EXPECT_EQ(parsed, kFont4x10DCA);

  // Out-of-range enum values fall back to default.
  EXPECT_EQ(
      Font4x10Glyphs(kFont4x10NumFonts), Font4x10Glyphs(kFont4x10Default));
  EXPECT_STREQ(Font4x10Name(kFont4x10NumFonts), Font4x10Name(kFont4x10Default));
  EXPECT_STREQ(
      Font4x10Label(kFont4x10NumFonts), Font4x10Label(kFont4x10Default));
}

TEST(FontsTest, Font4x10GlyphsFitFourBits) {
  for (int f = 0; f < kFont4x10NumFonts; ++f) {
    const Font4x10Table* table = Font4x10Glyphs(static_cast<Font4x10>(f));
    ASSERT_NE(table, nullptr);
    bool has_ink_for_A = false;
    for (int glyph = 0; glyph < kFont4x10NumGlyphs; ++glyph) {
      for (int row = 0; row < kFont4x10Height; ++row) {
        const uint8_t bits = (*table)[glyph][row];
        EXPECT_LE(bits, 0x0Fu)
            << "font=" << f << " glyph=" << glyph << " row=" << row;
        if (glyph == 'A' && bits != 0) {
          has_ink_for_A = true;
        }
      }
    }
    EXPECT_TRUE(has_ink_for_A) << "font=" << f;
  }
}

TEST(FontsTest, Font4x9NamesAndTables) {
  const struct {
    Font4x9 font;
    const char* name;
  } kExpected[] = {
      {kFont4x9Ymini, "ymini"},
      {kFont4x9Atari800, "atari800"},
      {kFont4x9Miniwi, "miniwi"},
  };
  static_assert(
      sizeof(kExpected) / sizeof(kExpected[0]) == kFont4x9NumFonts,
      "Expected table must cover every Font4x9");

  for (const auto& entry : kExpected) {
    EXPECT_NE(Font4x9Glyphs(entry.font), nullptr);
    EXPECT_STREQ(Font4x9Name(entry.font), entry.name);

    Font4x9 parsed = kFont4x9NumFonts;
    EXPECT_TRUE(Font4x9FromName(entry.name, &parsed));
    EXPECT_EQ(parsed, entry.font);
  }

  Font4x9 parsed = kFont4x9Default;
  EXPECT_TRUE(Font4x9FromName("ATARI800", &parsed));
  EXPECT_EQ(parsed, kFont4x9Atari800);
  EXPECT_TRUE(Font4x9FromName("MiNiWi", &parsed));
  EXPECT_EQ(parsed, kFont4x9Miniwi);

  parsed = kFont4x9Miniwi;
  EXPECT_FALSE(Font4x9FromName("terminal", &parsed));
  EXPECT_FALSE(Font4x9FromName("unknown", &parsed));
  EXPECT_FALSE(Font4x9FromName("", &parsed));
  EXPECT_FALSE(Font4x9FromName(nullptr, &parsed));
  EXPECT_EQ(parsed, kFont4x9Miniwi);

  EXPECT_EQ(Font4x9Glyphs(kFont4x9NumFonts), Font4x9Glyphs(kFont4x9Default));
  EXPECT_STREQ(Font4x9Name(kFont4x9NumFonts), Font4x9Name(kFont4x9Default));
}

// Verify that every committed 4x9 glyph matches the derivation rule in
// shared/fonts/generate-fonts.ts against the source 4x10 table.
TEST(FontsTest, Font4x9MatchesDerivationFrom4x10) {
  const struct {
    Font4x9 font9;
    Font4x10 font10;
  } kPairs[] = {
      {kFont4x9Ymini, kFont4x10Ymini},
      {kFont4x9Atari800, kFont4x10Atari800},
      {kFont4x9Miniwi, kFont4x10Miniwi},
  };

  for (const auto& pair : kPairs) {
    const Font4x9Table* t9 = Font4x9Glyphs(pair.font9);
    const Font4x10Table* t10 = Font4x10Glyphs(pair.font10);
    ASSERT_NE(t9, nullptr);
    ASSERT_NE(t10, nullptr);

    for (int code = 0; code < kFont4x9NumGlyphs; ++code) {
      const bool is_box = code >= 0xB0 && code <= 0xDF;
      const int start = !is_box && (*t10)[code][kFont4x10Height - 1] != 0 &&
                                (*t10)[code][0] == 0
                            ? 1
                            : 0;
      for (int row = 0; row < kFont4x9Height; ++row) {
        EXPECT_EQ((*t9)[code][row], (*t10)[code][start + row])
            << "font=" << Font4x9Name(pair.font9) << " code=0x" << std::hex
            << code << " row=" << std::dec << row;
        EXPECT_LE((*t9)[code][row], 0x0Fu);
      }
    }
  }
}

}  // namespace
