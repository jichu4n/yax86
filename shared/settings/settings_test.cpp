#include "shared/settings/settings.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace {

struct TestHookState {
  std::vector<std::pair<std::string, std::string>> pairs;
  std::vector<std::string> ignored;
  std::string font = "default";
  std::string extra = "default";
  bool reject_extra_as_problem = false;
};

void OnPair(const char* key, const char* value, void* context) {
  auto* state = static_cast<TestHookState*>(context);
  state->pairs.emplace_back(key, value);
}

bool TakeFont(const char* value, void* context) {
  auto* state = static_cast<TestHookState*>(context);
  if (std::strcmp(value, "ymini") == 0 || std::strcmp(value, "atari800") == 0) {
    state->font = value;
    return true;
  }
  return false;
}

CardSettingsKeyResult TakeExtra(
    const char* key, const char* value, void* context,
    char problem[kConfigFileProblemLength + 1]) {
  auto* state = static_cast<TestHookState*>(context);
  if (std::strcmp(key, "extra_mode") == 0) {
    if (std::strcmp(value, "fast") == 0) {
      state->extra = value;
      return kCardSettingsKeyHandled;
    }
    if (state->reject_extra_as_problem) {
      std::snprintf(
          problem, kConfigFileProblemLength + 1, "extra_mode is invalid");
      return kCardSettingsKeyProblem;
    }
    return kCardSettingsKeyIgnoredValue;
  }
  return kCardSettingsKeyUnknown;
}

void OnIgnored(const char* key, const char* value, void* context) {
  auto* state = static_cast<TestHookState*>(context);
  if (value == nullptr) {
    state->ignored.push_back(key);
  } else {
    state->ignored.push_back(std::string(key) + "=" + value);
  }
}

TEST(SettingsTest, DefaultsFromEmptyText) {
  char text[] = "";
  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = {};
  ASSERT_TRUE(CardSettingsParse(text, &settings, nullptr, problem)) << problem;
  EXPECT_STREQ(settings.boot_default, "");
  EXPECT_EQ(settings.boot_delay, kSettingsDefaultBootDelay);
  EXPECT_EQ(settings.display_timeout, kSettingsDefaultDisplayTimeout);
  EXPECT_EQ(settings.display_brightness, kSettingsDefaultDisplayBrightness);
  EXPECT_EQ(settings.keyboard_brightness, kSettingsDefaultKeyboardBrightness);
  EXPECT_FALSE(settings.has_display_brightness);
  EXPECT_FALSE(settings.has_keyboard_brightness);
}

TEST(SettingsTest, ParseFullConfigWithHooks) {
  char text[] =
      "\xEF\xBB\xBF"
      "# Card settings\n"
      "BOOT_DEFAULT = DOS330 # inline comment\n"
      "boot_delay=NEVER\n"
      "font=atari800\n"
      "display_timeout=0\n"
      "display_brightness=128\n"
      "keyboard_brightness=64\n"
      "extra_mode=fast\n"
      "unknown_future_key=123\n";

  TestHookState state;
  const CardSettingsHooks hooks = {
      OnPair, TakeFont, TakeExtra, OnIgnored, &state,
  };
  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = {};
  ASSERT_TRUE(CardSettingsParse(text, &settings, &hooks, problem)) << problem;

  EXPECT_STREQ(settings.boot_default, "DOS330");
  EXPECT_EQ(settings.boot_delay, kSettingsBootDelayNever);
  EXPECT_EQ(settings.display_timeout, 0u);
  EXPECT_EQ(settings.display_brightness, 128u);
  EXPECT_EQ(settings.keyboard_brightness, 64u);
  EXPECT_TRUE(settings.has_display_brightness);
  EXPECT_TRUE(settings.has_keyboard_brightness);
  EXPECT_EQ(state.font, "atari800");
  EXPECT_EQ(state.extra, "fast");
  EXPECT_EQ(state.pairs.size(), 8u);
  ASSERT_EQ(state.ignored.size(), 1u);
  EXPECT_EQ(state.ignored[0], "unknown_future_key");
}

TEST(SettingsTest, BoundaryValuesAccepted) {
  char text[] =
      "boot_default=\"\"\n"
      "boot_delay=60\n"
      "display_timeout=3600\n"
      "display_brightness=1\n"
      "keyboard_brightness=0\n";
  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = {};
  ASSERT_TRUE(CardSettingsParse(text, &settings, nullptr, problem)) << problem;

  EXPECT_STREQ(settings.boot_default, "");
  EXPECT_EQ(settings.boot_delay, 60u);
  EXPECT_EQ(settings.display_timeout, 3600u);
  EXPECT_EQ(settings.display_brightness, 1u);
  EXPECT_EQ(settings.keyboard_brightness, 0u);
  EXPECT_TRUE(settings.has_display_brightness);
  EXPECT_TRUE(settings.has_keyboard_brightness);
}

TEST(SettingsTest, UnknownFontAndExtraNamedValueIgnoredAndKeepDefaults) {
  char text[] =
      "font=missing_font\n"
      "extra_mode=turbo\n";
  TestHookState state;
  const CardSettingsHooks hooks = {
      nullptr, TakeFont, TakeExtra, OnIgnored, &state,
  };
  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = {};
  ASSERT_TRUE(CardSettingsParse(text, &settings, &hooks, problem)) << problem;

  EXPECT_EQ(state.font, "default");
  EXPECT_EQ(state.extra, "default");
  ASSERT_EQ(state.ignored.size(), 2u);
  EXPECT_EQ(state.ignored[0], "font=missing_font");
  EXPECT_EQ(state.ignored[1], "extra_mode=turbo");
}

TEST(SettingsTest, NullTakeFontReportsFontAsIgnoredValue) {
  char text[] = "font=ymini\n";
  TestHookState state;
  const CardSettingsHooks hooks = {
      nullptr, nullptr, nullptr, OnIgnored, &state,
  };
  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = {};
  ASSERT_TRUE(CardSettingsParse(text, &settings, &hooks, problem)) << problem;

  ASSERT_EQ(state.ignored.size(), 1u);
  EXPECT_EQ(state.ignored[0], "font=ymini");
}

TEST(SettingsTest, InvalidValuesKeepReadingAndReportFirstProblem) {
  char text[] =
      "boot_default=DOS330\n"
      "boot_delay=61\n"
      "boot_default=thirteenchars\n"
      "display_timeout=3601\n"
      "display_brightness=0\n"
      "keyboard_brightness=256\n"
      "display_brightness=200\n"
      "keyboard_brightness=32\n";
  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = {};
  EXPECT_FALSE(CardSettingsParse(text, &settings, nullptr, problem));
  EXPECT_STREQ(problem, "line 2: boot_delay is not 0 to 60 or never");

  // Earlier valid boot_default is not wiped by the later invalid one, and later
  // valid brightness lines are still applied.
  EXPECT_STREQ(settings.boot_default, "DOS330");
  EXPECT_EQ(settings.boot_delay, kSettingsDefaultBootDelay);
  EXPECT_EQ(settings.display_timeout, kSettingsDefaultDisplayTimeout);
  EXPECT_EQ(settings.display_brightness, 200u);
  EXPECT_EQ(settings.keyboard_brightness, 32u);
  EXPECT_TRUE(settings.has_display_brightness);
  EXPECT_TRUE(settings.has_keyboard_brightness);
}

TEST(SettingsTest, ExtraHookProblemFailsAndKeepsReading) {
  char text[] =
      "extra_mode=bad\n"
      "boot_delay=10\n";
  TestHookState state;
  state.reject_extra_as_problem = true;
  const CardSettingsHooks hooks = {
      nullptr, nullptr, TakeExtra, OnIgnored, &state,
  };
  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = {};
  EXPECT_FALSE(CardSettingsParse(text, &settings, &hooks, problem));
  EXPECT_STREQ(problem, "line 1: extra_mode is invalid");
  EXPECT_EQ(settings.boot_delay, 10u);
}

TEST(SettingsTest, RejectsInvalidBootDefaultAndBrightnessBounds) {
  struct Case {
    const char* line;
    const char* expected_problem;
  };
  const Case cases[] = {
      {"boot_default=thirteenchars\n",
       "line 1: boot_default is not a VM's name"},
      {"boot_delay=abc\n", "line 1: boot_delay is not 0 to 60 or never"},
      {"display_timeout=3601\n", "line 1: display_timeout is not 0 to 3600"},
      {"display_brightness=0\n", "line 1: display_brightness is not 1 to 255"},
      {"display_brightness=256\n",
       "line 1: display_brightness is not 1 to 255"},
      {"keyboard_brightness=256\n",
       "line 1: keyboard_brightness is not 0 to 255"},
  };
  for (const Case& c : cases) {
    std::string mutable_text = c.line;
    CardSettings settings = {};
    char problem[kConfigFileProblemLength + 1] = {};
    EXPECT_FALSE(
        CardSettingsParse(&mutable_text[0], &settings, nullptr, problem))
        << c.line;
    EXPECT_STREQ(problem, c.expected_problem) << c.line;
  }
}

TEST(SettingsTest, FormatHelpersRoundTripThroughConfigFileFormatUpdate) {
  char delay_buf[kSettingsBootDelayValueSize];
  char timeout_buf[kSettingsDisplayTimeoutValueSize];
  char display_buf[kSettingsBrightnessValueSize];
  char keyboard_buf[kSettingsBrightnessValueSize];

  ConfigFileSetting updates[6];
  CardSettingsFormatBootDefault("BENCH", &updates[0]);
  CardSettingsFormatBootDelay(kSettingsBootDelayNever, delay_buf, &updates[1]);
  CardSettingsFormatFont("ymini", &updates[2]);
  CardSettingsFormatDisplayTimeout(300, timeout_buf, &updates[3]);
  CardSettingsFormatDisplayBrightness(191, display_buf, &updates[4]);
  CardSettingsFormatKeyboardBrightness(40, keyboard_buf, &updates[5]);

  char output[kConfigFileMaxBytes + 1] = {};
  uint16_t output_length = 0;
  char problem[kConfigFileProblemLength + 1] = {};
  ASSERT_TRUE(ConfigFileFormatUpdate(
      "# Keep comment\nother_key=stay\n", updates, 6, output, sizeof(output),
      &output_length, problem))
      << problem;

  TestHookState state;
  const CardSettingsHooks hooks = {
      nullptr, TakeFont, nullptr, OnIgnored, &state,
  };
  CardSettings parsed = {};
  ASSERT_TRUE(CardSettingsParse(output, &parsed, &hooks, problem)) << problem;
  EXPECT_STREQ(parsed.boot_default, "BENCH");
  EXPECT_EQ(parsed.boot_delay, kSettingsBootDelayNever);
  EXPECT_EQ(state.font, "ymini");
  EXPECT_EQ(parsed.display_timeout, 300u);
  EXPECT_EQ(parsed.display_brightness, 191u);
  EXPECT_EQ(parsed.keyboard_brightness, 40u);
  EXPECT_TRUE(parsed.has_display_brightness);
  EXPECT_TRUE(parsed.has_keyboard_brightness);
  ASSERT_EQ(state.ignored.size(), 1u);
  EXPECT_EQ(state.ignored[0], "other_key");

  // Numeric boot_delay formats as digits.
  ConfigFileSetting numeric_delay;
  CardSettingsFormatBootDelay(0, delay_buf, &numeric_delay);
  EXPECT_STREQ(numeric_delay.key, "boot_delay");
  EXPECT_STREQ(numeric_delay.value, "0");
}

}  // namespace
