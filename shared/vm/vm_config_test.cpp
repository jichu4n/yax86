#include "shared/vm/vm_config.h"

#include <gtest/gtest.h>

#include <cstring>
#include <string>
#include <vector>

namespace {

void RecordIgnored(
    const char* path, const char* key, const char* value, void* context) {
  auto* ignored = static_cast<std::vector<std::string>*>(context);
  if (value == nullptr) {
    ignored->push_back(std::string(path) + ":" + key);
  } else {
    ignored->push_back(std::string(path) + ":" + key + "=" + value);
  }
}

TEST(VMConfigTest, EntryMakeUppercasesAndFormatsPath) {
  VMEntry entry = {};
  ASSERT_TRUE(VMEntryMake("dos330", &entry));
  EXPECT_STREQ(entry.name, "DOS330");
  EXPECT_STREQ(entry.path, "yax86/vm/DOS330/vm.cfg");

  EXPECT_FALSE(VMEntryMake("thirteenchars", &entry));
}

TEST(VMConfigTest, ParseFullConfigAndDefaults) {
  VMEntry entry = {};
  ASSERT_TRUE(VMEntryMake("work", &entry));

  char text[] =
      "# A full VM config\n"
      "fd1=../../images/dos/disk01.img\n"
      "fd1_type=720k\n"
      "fd2=\"\"\n"
      "fd2_type=1.44m\n"
      "hd1=hd1.img\n"
      "hd2=/shared/tools.img\n"
      "video_adapter=MDA\n"
      "memory_kb=512\n"
      "speed=max\n"
      "future_key=hello\n";

  VMConfig config = {};
  std::vector<std::string> ignored;
  char problem[kVMProblemLength + 1] = {};
  ASSERT_TRUE(
      VMConfigParse(&entry, text, &config, RecordIgnored, &ignored, problem))
      << problem;

  EXPECT_STREQ(config.drives[kVMDriveFD1], "yax86/images/dos/disk01.img");
  EXPECT_STREQ(config.drives[kVMDriveFD2], "");
  EXPECT_STREQ(config.drives[kVMDriveHD1], "yax86/vm/WORK/hd1.img");
  EXPECT_STREQ(config.drives[kVMDriveHD2], "shared/tools.img");
  EXPECT_TRUE(config.is_present[kVMDriveFD1]);
  EXPECT_TRUE(config.is_present[kVMDriveFD2]);
  EXPECT_TRUE(config.is_present[kVMDriveHD1]);
  EXPECT_TRUE(config.is_present[kVMDriveHD2]);
  EXPECT_EQ(config.floppy_types[0], Y_FDC_DRIVE_TYPE_720KB);
  EXPECT_EQ(config.floppy_types[1], Y_FDC_DRIVE_TYPE_1440KB);
  EXPECT_EQ(config.video_adapter, Y_VIDEO_ADAPTER_MDA);
  EXPECT_EQ(config.memory_kb, 512u);
  EXPECT_EQ(config.speed, kVMSpeedMax);
  ASSERT_EQ(ignored.size(), 1u);
  EXPECT_EQ(ignored[0], "yax86/vm/WORK/vm.cfg:future_key");
}

TEST(VMConfigTest, ParseEmptyConfigUsesDefaults) {
  VMEntry entry = {};
  ASSERT_TRUE(VMEntryMake("empty", &entry));
  char text[] = "";
  VMConfig config = {};
  char problem[kVMProblemLength + 1] = {};
  ASSERT_TRUE(VMConfigParse(&entry, text, &config, nullptr, nullptr, problem));
  EXPECT_FALSE(config.is_present[kVMDriveFD2]);
  EXPECT_EQ(config.floppy_types[0], Y_FDC_DRIVE_TYPE_360KB);
  EXPECT_EQ(config.floppy_types[1], Y_FDC_DRIVE_TYPE_360KB);
  EXPECT_EQ(config.video_adapter, Y_VIDEO_ADAPTER_CGA);
  EXPECT_EQ(config.memory_kb, kVMDefaultMemoryKB);
  EXPECT_EQ(config.speed, kVMSpeed1x);
}

TEST(VMConfigTest, IgnoresUnknownNamedValuesAndKeepsDefaults) {
  VMEntry entry = {};
  ASSERT_TRUE(VMEntryMake("future", &entry));
  VMConfig config = {};
  std::vector<std::string> ignored;
  char problem[kVMProblemLength + 1] = {};

  char text[] =
      "video_adapter=ega\n"
      "speed=2x\n"
      "memory_kb=512\n";
  ASSERT_TRUE(
      VMConfigParse(&entry, text, &config, RecordIgnored, &ignored, problem))
      << problem;
  EXPECT_EQ(config.video_adapter, Y_VIDEO_ADAPTER_CGA);
  EXPECT_EQ(config.speed, kVMSpeed1x);
  EXPECT_TRUE(config.has_unknown_video_adapter);
  EXPECT_TRUE(config.has_unknown_speed);
  EXPECT_EQ(config.memory_kb, 512u);
  ASSERT_EQ(ignored.size(), 2u);
  EXPECT_EQ(ignored[0], "yax86/vm/FUTURE/vm.cfg:video_adapter=ega");
  EXPECT_EQ(ignored[1], "yax86/vm/FUTURE/vm.cfg:speed=2x");

  // A later valid line for the same key clears the unknown flag.
  char overridden[] =
      "video_adapter=ega\n"
      "video_adapter=mda\n"
      "speed=2x\n"
      "speed=max\n";
  ignored.clear();
  ASSERT_TRUE(VMConfigParse(
      &entry, overridden, &config, RecordIgnored, &ignored, problem))
      << problem;
  EXPECT_EQ(config.video_adapter, Y_VIDEO_ADAPTER_MDA);
  EXPECT_EQ(config.speed, kVMSpeedMax);
  EXPECT_FALSE(config.has_unknown_video_adapter);
  EXPECT_FALSE(config.has_unknown_speed);
  ASSERT_EQ(ignored.size(), 2u);

  // Formatting a save omits keys whose value is still unknown, preserving the
  // original lines in vm.cfg, and includes them once cleared.
  const char* original =
      "fd1=fd1.img\n"
      "video_adapter=ega\n"
      "memory_kb=512\n"
      "speed=2x\n";
  const char* drives[kNumVMDrives] = {
      "yax86/vm/FUTURE/new.img", nullptr, nullptr, nullptr};
  const YFDCDriveType floppy_types[kNumVMFloppyDrives] = {
      Y_FDC_DRIVE_TYPE_360KB, Y_FDC_DRIVE_TYPE_360KB};
  VMMachine machine = {
      .video_adapter = Y_VIDEO_ADAPTER_CGA,
      .memory_kb = 512,
      .speed = kVMSpeed1x,
      .has_unknown_video_adapter = true,
      .has_unknown_speed = true,
  };
  VMConfigSaveData save_data = {};
  ASSERT_TRUE(VMConfigFormatSave(
      &entry, drives, floppy_types, &machine, &save_data, problem))
      << problem;
  EXPECT_EQ(save_data.num_settings, kVMConfigMaxSaveSettings - 2);
  char updated[kConfigFileMaxBytes + 1] = {};
  uint16_t length = 0;
  ASSERT_TRUE(ConfigFileFormatUpdate(
      original, save_data.settings, save_data.num_settings, updated,
      sizeof(updated), &length, problem))
      << problem;
  EXPECT_NE(std::strstr(updated, "fd1=new.img\n"), nullptr);
  EXPECT_NE(std::strstr(updated, "video_adapter=ega\n"), nullptr);
  EXPECT_NE(std::strstr(updated, "speed=2x\n"), nullptr);

  // Clearing has_unknown_speed writes the chosen speed while still keeping
  // video_adapter=ega intact.
  machine.speed = kVMSpeedMax;
  machine.has_unknown_speed = false;
  ASSERT_TRUE(VMConfigFormatSave(
      &entry, drives, floppy_types, &machine, &save_data, problem))
      << problem;
  EXPECT_EQ(save_data.num_settings, kVMConfigMaxSaveSettings - 1);
  char second_updated[kConfigFileMaxBytes + 1] = {};
  ASSERT_TRUE(ConfigFileFormatUpdate(
      updated, save_data.settings, save_data.num_settings, second_updated,
      sizeof(second_updated), &length, problem))
      << problem;
  EXPECT_NE(std::strstr(second_updated, "video_adapter=ega\n"), nullptr);
  EXPECT_NE(std::strstr(second_updated, "speed=max\n"), nullptr);
  EXPECT_EQ(std::strstr(second_updated, "speed=2x"), nullptr);
}

TEST(VMConfigTest, RejectsInvalidStrictValuesWhileReadingRestOfFile) {
  VMEntry entry = {};
  ASSERT_TRUE(VMEntryMake("bad", &entry));
  VMConfig config = {};
  char problem[kVMProblemLength + 1] = {};

  char bad_mem[] =
      "memory_kb=100\n"
      "fd1=disk01.img\n"
      "hd1=hd1.img\n";
  EXPECT_FALSE(
      VMConfigParse(&entry, bad_mem, &config, nullptr, nullptr, problem));
  EXPECT_NE(std::strstr(problem, "memory_kb"), nullptr);
  EXPECT_EQ(config.memory_kb, kVMDefaultMemoryKB);
  EXPECT_STREQ(config.drives[kVMDriveFD1], "yax86/vm/BAD/disk01.img");
  EXPECT_STREQ(config.drives[kVMDriveHD1], "yax86/vm/BAD/hd1.img");

  char bad_floppy[] = "fd1_type=2.88m\n";
  EXPECT_FALSE(
      VMConfigParse(&entry, bad_floppy, &config, nullptr, nullptr, problem));
  EXPECT_NE(std::strstr(problem, "fd1_type"), nullptr);

  char bad_path[] = "fd1=../../../../escape.img\n";
  EXPECT_FALSE(
      VMConfigParse(&entry, bad_path, &config, nullptr, nullptr, problem));
  EXPECT_NE(std::strstr(problem, "fd1"), nullptr);
}

TEST(VMConfigTest, NameAndLabelHelpers) {
  EXPECT_STREQ(VMConfigFloppyDriveTypeName(Y_FDC_DRIVE_TYPE_360KB), "360k");
  EXPECT_STREQ(VMConfigFloppyDriveTypeName(Y_FDC_DRIVE_TYPE_720KB), "720k");
  EXPECT_STREQ(VMConfigFloppyDriveTypeName(Y_FDC_DRIVE_TYPE_1200KB), "1.2m");
  EXPECT_STREQ(VMConfigFloppyDriveTypeName(Y_FDC_DRIVE_TYPE_1440KB), "1.44m");
  EXPECT_STREQ(VMConfigFloppyDriveTypeLabel(Y_FDC_DRIVE_TYPE_360KB), "360KB");
  EXPECT_STREQ(VMConfigFloppyDriveTypeLabel(Y_FDC_DRIVE_TYPE_720KB), "720KB");
  EXPECT_STREQ(VMConfigFloppyDriveTypeLabel(Y_FDC_DRIVE_TYPE_1200KB), "1.2MB");
  EXPECT_STREQ(VMConfigFloppyDriveTypeLabel(Y_FDC_DRIVE_TYPE_1440KB), "1.44MB");
  EXPECT_STREQ(VMConfigVideoAdapterName(Y_VIDEO_ADAPTER_CGA), "cga");
  EXPECT_STREQ(VMConfigVideoAdapterName(Y_VIDEO_ADAPTER_MDA), "mda");
  EXPECT_STREQ(VMConfigVideoAdapterLabel(Y_VIDEO_ADAPTER_CGA), "CGA");
  EXPECT_STREQ(VMConfigVideoAdapterLabel(Y_VIDEO_ADAPTER_MDA), "MDA");
  EXPECT_STREQ(VMConfigSpeedName(kVMSpeed1x), "1x");
  EXPECT_STREQ(VMConfigSpeedName(kVMSpeedMax), "max");
  EXPECT_STREQ(VMConfigSpeedLabel(kVMSpeed1x), "4.77MHz");
  EXPECT_STREQ(VMConfigSpeedLabel(kVMSpeedMax), "Max");
}

TEST(VMConfigTest, FormatSaveAndDriveSettingRoundTripThroughParser) {
  VMEntry entry = {};
  ASSERT_TRUE(VMEntryMake("work", &entry));

  const char* drives[kNumVMDrives] = {
      "yax86/images/dos/disk01.img",
      "",
      "yax86/vm/WORK/hd1.img",
      "shared/tools.img",
  };
  const YFDCDriveType floppy_types[kNumVMFloppyDrives] = {
      Y_FDC_DRIVE_TYPE_720KB,
      Y_FDC_DRIVE_TYPE_1440KB,
  };
  const VMMachine machine = {
      .video_adapter = Y_VIDEO_ADAPTER_MDA,
      .memory_kb = 512,
      .speed = kVMSpeedMax,
  };

  VMConfigSaveData save_data = {};
  char problem[kVMProblemLength + 1] = {};
  ASSERT_TRUE(VMConfigFormatSave(
      &entry, drives, floppy_types, &machine, &save_data, problem))
      << problem;

  char text[kConfigFileMaxBytes + 1] = {};
  uint16_t length = 0;
  ASSERT_TRUE(ConfigFileFormatUpdate(
      "", save_data.settings, save_data.num_settings, text, sizeof(text),
      &length, problem))
      << problem;

  // Keep a copy of the formatted text before in-place parsing.
  char saved_text[kConfigFileMaxBytes + 1] = {};
  std::memcpy(saved_text, text, length + 1);

  VMConfig parsed = {};
  ASSERT_TRUE(VMConfigParse(&entry, text, &parsed, nullptr, nullptr, problem))
      << problem;
  EXPECT_STREQ(parsed.drives[kVMDriveFD1], "yax86/images/dos/disk01.img");
  EXPECT_STREQ(parsed.drives[kVMDriveFD2], "");
  EXPECT_STREQ(parsed.drives[kVMDriveHD1], "yax86/vm/WORK/hd1.img");
  EXPECT_STREQ(parsed.drives[kVMDriveHD2], "shared/tools.img");
  EXPECT_TRUE(parsed.is_present[kVMDriveFD2]);
  EXPECT_EQ(parsed.floppy_types[0], Y_FDC_DRIVE_TYPE_720KB);
  EXPECT_EQ(parsed.floppy_types[1], Y_FDC_DRIVE_TYPE_1440KB);
  EXPECT_EQ(parsed.video_adapter, Y_VIDEO_ADAPTER_MDA);
  EXPECT_EQ(parsed.memory_kb, 512u);
  EXPECT_EQ(parsed.speed, kVMSpeedMax);

  // Update FD2 via VMConfigFormatDriveSetting and confirm round-trip.
  char drive_value[kFSMaxPath + 2] = {};
  ConfigFileSetting drive_setting = {};
  ASSERT_TRUE(VMConfigFormatDriveSetting(
      &parsed, kVMDriveFD2, "yax86/images/dos/disk02.img", drive_value,
      &drive_setting, problem))
      << problem;
  ASSERT_TRUE(ConfigFileFormatUpdate(
      saved_text, &drive_setting, 1, text, sizeof(text), &length, problem))
      << problem;

  VMConfig updated = {};
  ASSERT_TRUE(VMConfigParse(&entry, text, &updated, nullptr, nullptr, problem))
      << problem;
  EXPECT_STREQ(updated.drives[kVMDriveFD2], "yax86/images/dos/disk02.img");
  EXPECT_EQ(updated.memory_kb, 512u);
  EXPECT_EQ(updated.speed, kVMSpeedMax);

  // Omitting FD2 (NULL) removes both fd2 and fd2_type.
  const char* single_floppy_drives[kNumVMDrives] = {
      "yax86/images/dos/disk01.img", nullptr, nullptr, nullptr};
  ASSERT_TRUE(VMConfigFormatSave(
      &entry, single_floppy_drives, floppy_types, &machine, &save_data,
      problem))
      << problem;
  ASSERT_TRUE(ConfigFileFormatUpdate(
      saved_text, save_data.settings, save_data.num_settings, text,
      sizeof(text), &length, problem))
      << problem;
  VMConfig stripped = {};
  ASSERT_TRUE(VMConfigParse(&entry, text, &stripped, nullptr, nullptr, problem))
      << problem;
  EXPECT_FALSE(stripped.is_present[kVMDriveFD2]);
  EXPECT_EQ(stripped.floppy_types[1], Y_FDC_DRIVE_TYPE_360KB);
}

}  // namespace
