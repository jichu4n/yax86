#include "shared/settings/settings_fatfs.h"

#include <gtest/gtest.h>

#include <cstring>
#include <string>
#include <vector>

#include "ff.h"
#include "shared/fs/fatfs_test_disk.h"
#include "shared/fs/fs_fatfs.h"

namespace {

void WriteFile(const char* path, const std::string& contents) {
  FIL file;
  ASSERT_EQ(f_open(&file, path, FA_WRITE | FA_CREATE_ALWAYS), FR_OK) << path;
  UINT written = 0;
  ASSERT_EQ(
      f_write(
          &file, contents.data(), static_cast<UINT>(contents.size()), &written),
      FR_OK);
  ASSERT_EQ(written, contents.size());
  ASSERT_EQ(f_close(&file), FR_OK);
}

void CreateVM(const char* name) {
  f_mkdir("yax86");
  f_mkdir("yax86/vm");
  VMEntry entry = {};
  ASSERT_TRUE(VMEntryMake(name, &entry));
  std::string dir = std::string("yax86/vm/") + entry.name;
  f_mkdir(dir.c_str());
  WriteFile(entry.path, "video_adapter=cga\n");
}

bool TakeFont(const char* value, void* context) {
  auto* font = static_cast<std::string*>(context);
  if (std::strcmp(value, "ymini") == 0 || std::strcmp(value, "miniwi") == 0) {
    *font = value;
    return true;
  }
  return false;
}

class SettingsFatFsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fatfs_test::FormatFreshFat12Disk();
    ASSERT_EQ(f_mount(&volume_, "", 1), FR_OK);
  }

  void TearDown() override { f_mount(nullptr, "", 0); }

  FATFS volume_{};
};

TEST_F(SettingsFatFsTest, MissingFileReturnsTrueWithDefaults) {
  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = "stale";
  ASSERT_TRUE(CardSettingsFatFsRead(&settings, nullptr, problem));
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

TEST_F(SettingsFatFsTest, CreatesFolderAndSavesAllSettings) {
  char problem[kConfigFileProblemLength + 1] = {};
  // Starts on a blank volume with no yax86/ folder yet.
  ASSERT_TRUE(
      CardSettingsFatFsSaveBootDelay(kCardSettingsBootDelayNever, problem))
      << problem;
  EXPECT_TRUE(FSExists(kCardSettingsPath));

  ASSERT_TRUE(CardSettingsFatFsSaveFont("miniwi", problem)) << problem;
  ASSERT_TRUE(CardSettingsFatFsSaveDisplayTimeout(600, problem)) << problem;
  ASSERT_TRUE(CardSettingsFatFsSaveDisplayBrightness(128, problem)) << problem;
  ASSERT_TRUE(CardSettingsFatFsSaveKeyboardBrightness(32, problem)) << problem;
  ASSERT_TRUE(CardSettingsFatFsSaveBrightness(200, 16, problem)) << problem;

  CreateVM("DOS330");
  ASSERT_TRUE(CardSettingsFatFsSaveBootDefault("DOS330", problem)) << problem;

  std::string font = "default";
  const CardSettingsHooks hooks = {
      nullptr, TakeFont, nullptr, nullptr, &font,
  };
  CardSettings read_back = {};
  ASSERT_TRUE(CardSettingsFatFsRead(&read_back, &hooks, problem)) << problem;
  EXPECT_STREQ(read_back.boot_default, "DOS330");
  EXPECT_EQ(read_back.boot_delay, kCardSettingsBootDelayNever);
  EXPECT_EQ(font, "miniwi");
  EXPECT_EQ(read_back.display_timeout, 600u);
  EXPECT_EQ(read_back.display_brightness, 200u);
  EXPECT_EQ(read_back.keyboard_brightness, 16u);
  EXPECT_TRUE(read_back.has_display_brightness);
  EXPECT_TRUE(read_back.has_keyboard_brightness);
}

TEST_F(SettingsFatFsTest, MissingBootDefaultVMClearedAndReported) {
  ASSERT_EQ(f_mkdir("yax86"), FR_OK);
  WriteFile(kCardSettingsPath, "boot_default=MISSING\nboot_delay=12\n");

  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = {};
  EXPECT_FALSE(CardSettingsFatFsRead(&settings, nullptr, problem));
  EXPECT_STREQ(problem, "no VM named MISSING");
  EXPECT_STREQ(settings.boot_default, "");
  EXPECT_EQ(settings.boot_delay, 12u);
}

TEST_F(SettingsFatFsTest, EarlierParseProblemPreservedWhenBootDefaultMissing) {
  ASSERT_EQ(f_mkdir("yax86"), FR_OK);
  WriteFile(
      kCardSettingsPath,
      "boot_delay=999\n"
      "boot_default=MISSING\n"
      "display_timeout=45\n");

  CardSettings settings = {};
  char problem[kConfigFileProblemLength + 1] = {};
  EXPECT_FALSE(CardSettingsFatFsRead(&settings, nullptr, problem));
  EXPECT_STREQ(problem, "line 1: boot_delay is not 0 to 60 or never");
  EXPECT_STREQ(settings.boot_default, "");
  EXPECT_EQ(settings.display_timeout, 45u);
}

}  // namespace
