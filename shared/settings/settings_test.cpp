#include "shared/settings/settings.h"

#include <gtest/gtest.h>

#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "ff.h"
#include "shared/fs/fatfs_test_disk.h"
#include "shared/fs/fs.h"

namespace {

struct TestHookState {
  std::vector<std::pair<std::string, std::string>> pairs;
  std::vector<std::string> ignored;
  std::string font = "default";
  std::string extra = "default";
};

void OnPair(const char* key, const char* value, void* context) {
  auto* state = static_cast<TestHookState*>(context);
  state->pairs.emplace_back(key, value);
}

bool TakeFont(const char* value, void* context) {
  auto* state = static_cast<TestHookState*>(context);
  if (std::strcmp(value, "ymini") == 0 || std::strcmp(value, "atari800") == 0 ||
      std::strcmp(value, "miniwi") == 0) {
    state->font = value;
    return true;
  }
  return false;
}

CardSettingsKeyResult TakeExtra(
    const char* key, const char* value, void* context) {
  auto* state = static_cast<TestHookState*>(context);
  if (std::strcmp(key, "extra_mode") == 0) {
    if (std::strcmp(value, "fast") == 0) {
      state->extra = value;
      return kCardSettingsKeyHandled;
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

void CreateVM(const char* name) {
  f_mkdir("yax86");
  f_mkdir("yax86/vm");
  VMEntry entry = {};
  ASSERT_TRUE(VMEntryMake(name, &entry));
  std::string dir = std::string("yax86/vm/") + entry.name;
  f_mkdir(dir.c_str());
  fatfs_test::WriteFile(entry.path, "video_adapter=cga\n");
}

class SettingsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fatfs_test::FormatFreshFat12Disk();
    ASSERT_EQ(f_mount(&volume_, "", 1), FR_OK);
  }

  void TearDown() override { f_mount(nullptr, "", 0); }

  void WriteSettings(const std::string& text) {
    f_mkdir(kCardSettingsDir);
    fatfs_test::WriteFile(kCardSettingsPath, text);
  }

  FATFS volume_{};
};

TEST_F(SettingsTest, MissingFileReturnsTrueWithDefaults) {
  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = "stale";
  ASSERT_TRUE(CardSettingsRead(&settings, nullptr, problem));
  EXPECT_STREQ(problem, "");
  EXPECT_STREQ(settings.boot_default, "");
  EXPECT_EQ(settings.boot_delay, kCardSettingsDefaultBootDelay);
  EXPECT_EQ(settings.display_timeout, kCardSettingsDefaultDisplayTimeout);
  EXPECT_EQ(settings.display_brightness, kCardSettingsDefaultDisplayBrightness);
  EXPECT_EQ(
      settings.keyboard_brightness, kCardSettingsDefaultKeyboardBrightness);
  EXPECT_FALSE(settings.has_display_brightness);
  EXPECT_FALSE(settings.has_keyboard_brightness);
}

TEST_F(SettingsTest, DefaultsFromEmptyFile) {
  WriteSettings("");
  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = {};
  ASSERT_TRUE(CardSettingsRead(&settings, nullptr, problem)) << problem;
  EXPECT_STREQ(settings.boot_default, "");
  EXPECT_EQ(settings.boot_delay, kCardSettingsDefaultBootDelay);
  EXPECT_EQ(settings.display_timeout, kCardSettingsDefaultDisplayTimeout);
  EXPECT_EQ(settings.display_brightness, kCardSettingsDefaultDisplayBrightness);
  EXPECT_EQ(
      settings.keyboard_brightness, kCardSettingsDefaultKeyboardBrightness);
  EXPECT_FALSE(settings.has_display_brightness);
  EXPECT_FALSE(settings.has_keyboard_brightness);
}

TEST_F(SettingsTest, ParseFullConfigWithHooks) {
  CreateVM("DOS330");
  WriteSettings(
      "\xEF\xBB\xBF"
      "# Card settings\n"
      "BOOT_DEFAULT = DOS330 # inline comment\n"
      "boot_delay=NEVER\n"
      "font=atari800\n"
      "display_timeout=0\n"
      "display_brightness=128\n"
      "keyboard_brightness=64\n"
      "extra_mode=fast\n"
      "unknown_future_key=123\n");

  TestHookState state;
  const CardSettingsHooks hooks = {
      OnPair, TakeFont, TakeExtra, OnIgnored, &state,
  };
  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = {};
  ASSERT_TRUE(CardSettingsRead(&settings, &hooks, problem)) << problem;

  EXPECT_STREQ(settings.boot_default, "DOS330");
  EXPECT_EQ(settings.boot_delay, kCardSettingsBootDelayNever);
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

TEST_F(SettingsTest, BoundaryValuesAccepted) {
  WriteSettings(
      "boot_default=\"\"\n"
      "boot_delay=60\n"
      "display_timeout=3600\n"
      "display_brightness=1\n"
      "keyboard_brightness=0\n");
  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = {};
  ASSERT_TRUE(CardSettingsRead(&settings, nullptr, problem)) << problem;

  EXPECT_STREQ(settings.boot_default, "");
  EXPECT_EQ(settings.boot_delay, 60u);
  EXPECT_EQ(settings.display_timeout, 3600u);
  EXPECT_EQ(settings.display_brightness, 1u);
  EXPECT_EQ(settings.keyboard_brightness, 0u);
  EXPECT_TRUE(settings.has_display_brightness);
  EXPECT_TRUE(settings.has_keyboard_brightness);
}

TEST_F(SettingsTest, UnknownFontAndExtraNamedValueIgnoredAndKeepDefaults) {
  WriteSettings(
      "font=missing_font\n"
      "extra_mode=turbo\n");
  TestHookState state;
  const CardSettingsHooks hooks = {
      nullptr, TakeFont, TakeExtra, OnIgnored, &state,
  };
  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = {};
  ASSERT_TRUE(CardSettingsRead(&settings, &hooks, problem)) << problem;

  EXPECT_EQ(state.font, "default");
  EXPECT_EQ(state.extra, "default");
  ASSERT_EQ(state.ignored.size(), 2u);
  EXPECT_EQ(state.ignored[0], "font=missing_font");
  EXPECT_EQ(state.ignored[1], "extra_mode=turbo");
}

TEST_F(SettingsTest, NullTakeFontReportsFontAsIgnoredValue) {
  WriteSettings("font=ymini\n");
  TestHookState state;
  const CardSettingsHooks hooks = {
      nullptr, nullptr, nullptr, OnIgnored, &state,
  };
  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = {};
  ASSERT_TRUE(CardSettingsRead(&settings, &hooks, problem)) << problem;

  ASSERT_EQ(state.ignored.size(), 1u);
  EXPECT_EQ(state.ignored[0], "font=ymini");
}

TEST_F(SettingsTest, InvalidValuesKeepReadingAndReportFirstProblem) {
  CreateVM("DOS330");
  WriteSettings(
      "boot_default=DOS330\n"
      "boot_delay=61\n"
      "boot_default=thirteenchars\n"
      "display_timeout=3601\n"
      "display_brightness=0\n"
      "keyboard_brightness=256\n"
      "display_brightness=200\n"
      "keyboard_brightness=32\n");
  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = {};
  EXPECT_FALSE(CardSettingsRead(&settings, nullptr, problem));
  EXPECT_STREQ(problem, "line 2: boot_delay is not 0 to 60 or never");

  // Earlier valid boot_default is not wiped by the later invalid one, and later
  // valid brightness lines are still applied.
  EXPECT_STREQ(settings.boot_default, "DOS330");
  EXPECT_EQ(settings.boot_delay, kCardSettingsDefaultBootDelay);
  EXPECT_EQ(settings.display_timeout, kCardSettingsDefaultDisplayTimeout);
  EXPECT_EQ(settings.display_brightness, 200u);
  EXPECT_EQ(settings.keyboard_brightness, 32u);
  EXPECT_TRUE(settings.has_display_brightness);
  EXPECT_TRUE(settings.has_keyboard_brightness);
}

TEST_F(SettingsTest, RejectsInvalidBootDefaultAndBrightnessBounds) {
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
    WriteSettings(c.line);
    CardSettings settings = {};
    char problem[kConfigFileProblemLength + 1] = {};
    EXPECT_FALSE(CardSettingsRead(&settings, nullptr, problem)) << c.line;
    EXPECT_STREQ(problem, c.expected_problem) << c.line;
  }
}

TEST_F(SettingsTest, CreatesFolderAndSavesAllSettings) {
  char problem[kConfigFileProblemLength + 1] = {};
  // Starts on a blank volume with no yax86/ folder yet.
  ASSERT_TRUE(CardSettingsSaveBootDelay(kCardSettingsBootDelayNever, problem))
      << problem;
  EXPECT_TRUE(FSExists(kCardSettingsPath));

  ASSERT_TRUE(CardSettingsSaveFont("miniwi", problem)) << problem;
  ASSERT_TRUE(CardSettingsSaveDisplayTimeout(600, problem)) << problem;
  ASSERT_TRUE(CardSettingsSaveDisplayBrightness(128, problem)) << problem;
  ASSERT_TRUE(CardSettingsSaveKeyboardBrightness(32, problem)) << problem;
  ASSERT_TRUE(CardSettingsSaveBrightness(200, 16, problem)) << problem;

  CreateVM("DOS330");
  ASSERT_TRUE(CardSettingsSaveBootDefault("DOS330", problem)) << problem;

  EXPECT_EQ(
      fatfs_test::ReadFile(kCardSettingsPath),
      "boot_delay=never\n"
      "font=miniwi\n"
      "display_timeout=600\n"
      "display_brightness=200\n"
      "keyboard_brightness=16\n"
      "boot_default=DOS330\n");

  TestHookState state;
  const CardSettingsHooks hooks = {
      nullptr, TakeFont, nullptr, OnIgnored, &state,
  };
  CardSettings read_back = {};
  ASSERT_TRUE(CardSettingsRead(&read_back, &hooks, problem)) << problem;
  EXPECT_STREQ(read_back.boot_default, "DOS330");
  EXPECT_EQ(read_back.boot_delay, kCardSettingsBootDelayNever);
  EXPECT_EQ(state.font, "miniwi");
  EXPECT_EQ(read_back.display_timeout, 600u);
  EXPECT_EQ(read_back.display_brightness, 200u);
  EXPECT_EQ(read_back.keyboard_brightness, 16u);
  EXPECT_TRUE(read_back.has_display_brightness);
  EXPECT_TRUE(read_back.has_keyboard_brightness);
}

TEST_F(SettingsTest, SavePreservesCommentsOtherKeysAndNumericBootDelay) {
  CreateVM("BENCH");
  WriteSettings("# Keep comment\nother_key=stay\n");

  char problem[kConfigFileProblemLength + 1] = {};
  ASSERT_TRUE(CardSettingsSaveBootDefault("BENCH", problem)) << problem;
  ASSERT_TRUE(CardSettingsSaveBootDelay(0, problem)) << problem;
  ASSERT_TRUE(CardSettingsSaveFont("ymini", problem)) << problem;
  ASSERT_TRUE(CardSettingsSaveDisplayTimeout(300, problem)) << problem;
  ASSERT_TRUE(CardSettingsSaveDisplayBrightness(191, problem)) << problem;
  ASSERT_TRUE(CardSettingsSaveKeyboardBrightness(40, problem)) << problem;

  EXPECT_EQ(
      fatfs_test::ReadFile(kCardSettingsPath),
      "# Keep comment\n"
      "other_key=stay\n"
      "boot_default=BENCH\n"
      "boot_delay=0\n"
      "font=ymini\n"
      "display_timeout=300\n"
      "display_brightness=191\n"
      "keyboard_brightness=40\n");

  TestHookState state;
  const CardSettingsHooks hooks = {
      nullptr, TakeFont, nullptr, OnIgnored, &state,
  };
  CardSettings parsed = {};
  ASSERT_TRUE(CardSettingsRead(&parsed, &hooks, problem)) << problem;
  EXPECT_STREQ(parsed.boot_default, "BENCH");
  EXPECT_EQ(parsed.boot_delay, 0u);
  EXPECT_EQ(state.font, "ymini");
  EXPECT_EQ(parsed.display_timeout, 300u);
  EXPECT_EQ(parsed.display_brightness, 191u);
  EXPECT_EQ(parsed.keyboard_brightness, 40u);
  EXPECT_TRUE(parsed.has_display_brightness);
  EXPECT_TRUE(parsed.has_keyboard_brightness);
  ASSERT_EQ(state.ignored.size(), 1u);
  EXPECT_EQ(state.ignored[0], "other_key");
}

TEST_F(SettingsTest, MissingBootDefaultVMClearedAndReported) {
  WriteSettings("boot_default=MISSING\nboot_delay=12\n");

  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = {};
  EXPECT_FALSE(CardSettingsRead(&settings, nullptr, problem));
  EXPECT_STREQ(problem, "no VM named MISSING");
  EXPECT_STREQ(settings.boot_default, "");
  EXPECT_EQ(settings.boot_delay, 12u);
}

TEST_F(SettingsTest, EarlierParseProblemPreservedWhenBootDefaultMissing) {
  WriteSettings(
      "boot_delay=999\n"
      "boot_default=MISSING\n"
      "display_timeout=45\n");

  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = {};
  EXPECT_FALSE(CardSettingsRead(&settings, nullptr, problem));
  EXPECT_STREQ(problem, "line 1: boot_delay is not 0 to 60 or never");
  EXPECT_STREQ(settings.boot_default, "");
  EXPECT_EQ(settings.display_timeout, 45u);
}

}  // namespace
