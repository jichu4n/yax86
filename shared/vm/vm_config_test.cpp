#include "shared/vm/vm_config.h"

#include <gtest/gtest.h>

#include <cstring>
#include <string>
#include <vector>

#include "ff.h"
#include "shared/fs/fatfs_test_disk.h"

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

class VMConfigDiskTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fatfs_test::FormatFreshFat12Disk();
    ASSERT_EQ(f_mount(&volume_, "", 1), FR_OK);
    ASSERT_EQ(f_mkdir("yax86"), FR_OK);
    ASSERT_EQ(f_mkdir("yax86/vm"), FR_OK);
  }

  void TearDown() override { f_mount(nullptr, "", 0); }

  VMEntry MakeVMDir(const char* name) {
    VMEntry entry = {};
    EXPECT_TRUE(VMEntryMake(name, &entry));
    std::string dir = std::string("yax86/vm/") + entry.name;
    f_mkdir(dir.c_str());
    return entry;
  }

  FATFS volume_{};
};

TEST(VMConfigTest, EntryMakeUppercasesAndFormatsPath) {
  VMEntry entry = {};
  ASSERT_TRUE(VMEntryMake("dos330", &entry));
  EXPECT_STREQ(entry.name, "DOS330");
  EXPECT_STREQ(entry.path, "yax86/vm/DOS330/vm.cfg");

  EXPECT_FALSE(VMEntryMake("thirteenchars", &entry));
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

TEST_F(VMConfigDiskTest, ParseFullConfigAndDefaults) {
  const VMEntry entry = MakeVMDir("work");
  fatfs_test::WriteFile(
      entry.path,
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
      "future_key=hello\n");

  VMConfig config = {};
  std::vector<std::string> ignored;
  char problem[kVMProblemLength + 1] = {};
  ASSERT_TRUE(VMConfigRead(&entry, &config, RecordIgnored, &ignored, problem))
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

TEST_F(VMConfigDiskTest, ParseEmptyConfigUsesDefaults) {
  const VMEntry entry = MakeVMDir("empty");
  fatfs_test::WriteFile(entry.path, "");

  VMConfig config = {};
  char problem[kVMProblemLength + 1] = {};
  ASSERT_TRUE(VMConfigRead(&entry, &config, nullptr, nullptr, problem))
      << problem;
  EXPECT_FALSE(config.is_present[kVMDriveFD2]);
  EXPECT_EQ(config.floppy_types[0], Y_FDC_DRIVE_TYPE_360KB);
  EXPECT_EQ(config.floppy_types[1], Y_FDC_DRIVE_TYPE_360KB);
  EXPECT_EQ(config.video_adapter, Y_VIDEO_ADAPTER_CGA);
  EXPECT_EQ(config.memory_kb, kVMDefaultMemoryKB);
  EXPECT_EQ(config.speed, kVMSpeed1x);
}

TEST_F(VMConfigDiskTest, IgnoresUnknownNamedValuesAndKeepsDefaults) {
  const VMEntry entry = MakeVMDir("future");
  VMConfig config = {};
  std::vector<std::string> ignored;
  char problem[kVMProblemLength + 1] = {};

  fatfs_test::WriteFile(
      entry.path,
      "video_adapter=ega\n"
      "speed=2x\n"
      "memory_kb=512\n");
  ASSERT_TRUE(VMConfigRead(&entry, &config, RecordIgnored, &ignored, problem))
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
  fatfs_test::WriteFile(
      entry.path,
      "video_adapter=ega\n"
      "video_adapter=mda\n"
      "speed=2x\n"
      "speed=max\n");
  ignored.clear();
  ASSERT_TRUE(VMConfigRead(&entry, &config, RecordIgnored, &ignored, problem))
      << problem;
  EXPECT_EQ(config.video_adapter, Y_VIDEO_ADAPTER_MDA);
  EXPECT_EQ(config.speed, kVMSpeedMax);
  EXPECT_FALSE(config.has_unknown_video_adapter);
  EXPECT_FALSE(config.has_unknown_speed);
  ASSERT_EQ(ignored.size(), 2u);

  // Saving omits keys whose value is still unknown, preserving the original
  // lines in vm.cfg, and writes them once cleared.
  fatfs_test::WriteFile(
      entry.path,
      "fd1=fd1.img\n"
      "video_adapter=ega\n"
      "memory_kb=512\n"
      "speed=2x\n");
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
  ASSERT_TRUE(VMConfigSave(&entry, drives, floppy_types, &machine, problem))
      << problem;
  EXPECT_EQ(
      fatfs_test::ReadFile(entry.path),
      "fd1=new.img\n"
      "video_adapter=ega\n"
      "memory_kb=512\n"
      "speed=2x\n"
      "fd1_type=360k\n");

  // Clearing has_unknown_speed writes the chosen speed while still keeping
  // video_adapter=ega intact.
  machine.speed = kVMSpeedMax;
  machine.has_unknown_speed = false;
  ASSERT_TRUE(VMConfigSave(&entry, drives, floppy_types, &machine, problem))
      << problem;
  EXPECT_EQ(
      fatfs_test::ReadFile(entry.path),
      "fd1=new.img\n"
      "video_adapter=ega\n"
      "memory_kb=512\n"
      "speed=max\n"
      "fd1_type=360k\n");
}

TEST_F(VMConfigDiskTest, RejectsInvalidStrictValuesWhileReadingRestOfFile) {
  const VMEntry entry = MakeVMDir("bad");
  VMConfig config = {};
  char problem[kVMProblemLength + 1] = {};

  fatfs_test::WriteFile(
      entry.path,
      "memory_kb=100\n"
      "fd1=disk01.img\n"
      "hd1=hd1.img\n");
  EXPECT_FALSE(VMConfigRead(&entry, &config, nullptr, nullptr, problem));
  EXPECT_NE(std::strstr(problem, "memory_kb"), nullptr);
  EXPECT_EQ(config.memory_kb, kVMDefaultMemoryKB);
  EXPECT_STREQ(config.drives[kVMDriveFD1], "yax86/vm/BAD/disk01.img");
  EXPECT_STREQ(config.drives[kVMDriveHD1], "yax86/vm/BAD/hd1.img");

  fatfs_test::WriteFile(entry.path, "fd1_type=2.88m\n");
  EXPECT_FALSE(VMConfigRead(&entry, &config, nullptr, nullptr, problem));
  EXPECT_NE(std::strstr(problem, "fd1_type"), nullptr);

  fatfs_test::WriteFile(entry.path, "fd1=../../../../escape.img\n");
  EXPECT_FALSE(VMConfigRead(&entry, &config, nullptr, nullptr, problem));
  EXPECT_NE(std::strstr(problem, "fd1"), nullptr);
}

TEST_F(VMConfigDiskTest, SaveAndSaveDriveRoundTripThroughRead) {
  const VMEntry entry = MakeVMDir("work");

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

  char problem[kVMProblemLength + 1] = {};
  ASSERT_TRUE(VMConfigSave(&entry, drives, floppy_types, &machine, problem))
      << problem;
  EXPECT_EQ(
      fatfs_test::ReadFile(entry.path),
      "fd1=../../images/dos/disk01.img\n"
      "fd2=\"\"\n"
      "hd1=hd1.img\n"
      "hd2=/shared/tools.img\n"
      "fd1_type=720k\n"
      "fd2_type=1.44m\n"
      "video_adapter=mda\n"
      "memory_kb=512\n"
      "speed=max\n");

  VMConfig parsed = {};
  ASSERT_TRUE(VMConfigRead(&entry, &parsed, nullptr, nullptr, problem))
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

  // Update FD2 via VMConfigSaveDrive and confirm round-trip.
  ASSERT_TRUE(VMConfigSaveDrive(
      &parsed, kVMDriveFD2, "yax86/images/dos/disk02.img", problem))
      << problem;

  VMConfig updated = {};
  ASSERT_TRUE(VMConfigRead(&entry, &updated, nullptr, nullptr, problem))
      << problem;
  EXPECT_STREQ(updated.drives[kVMDriveFD2], "yax86/images/dos/disk02.img");
  EXPECT_EQ(updated.memory_kb, 512u);
  EXPECT_EQ(updated.speed, kVMSpeedMax);

  // Omitting FD2 (NULL) removes both fd2 and fd2_type.
  const char* single_floppy_drives[kNumVMDrives] = {
      "yax86/images/dos/disk01.img", nullptr, nullptr, nullptr};
  ASSERT_TRUE(VMConfigSave(
      &entry, single_floppy_drives, floppy_types, &machine, problem))
      << problem;
  VMConfig stripped = {};
  ASSERT_TRUE(VMConfigRead(&entry, &stripped, nullptr, nullptr, problem))
      << problem;
  EXPECT_FALSE(stripped.is_present[kVMDriveFD2]);
  EXPECT_EQ(stripped.floppy_types[1], Y_FDC_DRIVE_TYPE_360KB);
}

TEST_F(VMConfigDiskTest, LongPathsWithSpecialCharsAndMaxLengthRoundTrip) {
  const VMEntry entry = MakeVMDir("long");
  const YFDCDriveType floppy_types[kNumVMFloppyDrives] = {
      Y_FDC_DRIVE_TYPE_1440KB,
      Y_FDC_DRIVE_TYPE_1440KB,
  };
  const VMMachine machine = {
      .video_adapter = Y_VIDEO_ADAPTER_CGA,
      .memory_kb = 640,
      .speed = kVMSpeedMax,
  };

  // Spaces, leading '#', embedded '#', '=', and quotes must be quoted/escaped
  // on write and read back verbatim.
  const char* special_drives[kNumVMDrives] = {
      "yax86/vm/LONG/#1 Prince of Persia (Disk 1 of 2).img",
      "yax86/Images/Game #2 [v=1.0].img",
      "yax86/vm/LONG/Hard Disk \"C\".img",
      "other/My Disk = #4.img",
  };
  char problem[kVMProblemLength + 1] = {};
  ASSERT_TRUE(
      VMConfigSave(&entry, special_drives, floppy_types, &machine, problem))
      << problem;
  const std::string saved = fatfs_test::ReadFile(entry.path);
  EXPECT_NE(
      saved.find("fd1=\"#1 Prince of Persia (Disk 1 of 2).img\"\n"),
      std::string::npos);
  EXPECT_NE(
      saved.find("fd2=\"../../Images/Game #2 [v=1.0].img\"\n"),
      std::string::npos);
  EXPECT_NE(saved.find("hd1=\"Hard Disk \\\"C\\\".img\"\n"), std::string::npos);
  EXPECT_NE(saved.find("hd2=\"/other/My Disk = #4.img\"\n"), std::string::npos);

  VMConfig parsed = {};
  ASSERT_TRUE(VMConfigRead(&entry, &parsed, nullptr, nullptr, problem))
      << problem;
  for (uint8_t i = 0; i < kNumVMDrives; ++i) {
    EXPECT_STREQ(parsed.drives[i], special_drives[i]);
  }

  // Four drives all at maximum path length (kFSMaxPath = 259) with spaces
  // must still fit within kConfigFileMaxBytes (2048) and round-trip cleanly.
  std::string max_paths[kNumVMDrives];
  const char* max_ptrs[kNumVMDrives];
  for (uint8_t i = 0; i < kNumVMDrives; ++i) {
    const std::string prefix = "other/Folder " + std::to_string(i) + "/";
    const std::string suffix = ".img";
    max_paths[i] =
        prefix +
        std::string(
            static_cast<size_t>(kFSMaxPath) - prefix.size() - suffix.size(),
            static_cast<char>('a' + i)) +
        suffix;
    ASSERT_EQ(max_paths[i].size(), static_cast<size_t>(kFSMaxPath));
    max_ptrs[i] = max_paths[i].c_str();
  }
  ASSERT_TRUE(VMConfigSave(&entry, max_ptrs, floppy_types, &machine, problem))
      << problem;
  const std::string max_saved = fatfs_test::ReadFile(entry.path);
  EXPECT_LE(max_saved.size(), static_cast<size_t>(kConfigFileMaxBytes));

  VMConfig max_parsed = {};
  ASSERT_TRUE(VMConfigRead(&entry, &max_parsed, nullptr, nullptr, problem))
      << problem;
  for (uint8_t i = 0; i < kNumVMDrives; ++i) {
    EXPECT_EQ(std::string(max_parsed.drives[i]), max_paths[i]);
  }
}

}  // namespace
