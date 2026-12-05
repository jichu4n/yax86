#include "shared/vm/vm_config.h"

#include <gtest/gtest.h>

#include <cstring>
#include <string>
#include <vector>

namespace {

void RecordIgnoredKey(const char* path, const char* key, void* context) {
  auto* ignored = static_cast<std::vector<std::string>*>(context);
  ignored->push_back(std::string(path) + ":" + key);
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
      VMConfigParse(&entry, text, &config, RecordIgnoredKey, &ignored, problem))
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

TEST(VMConfigTest, RejectsInvalidValues) {
  VMEntry entry = {};
  ASSERT_TRUE(VMEntryMake("bad", &entry));
  VMConfig config = {};
  char problem[kVMProblemLength + 1] = {};

  char bad_adapter[] = "video_adapter=ega\n";
  EXPECT_FALSE(
      VMConfigParse(&entry, bad_adapter, &config, nullptr, nullptr, problem));
  EXPECT_NE(std::strstr(problem, "video_adapter"), nullptr);

  char bad_mem[] = "memory_kb=100\n";
  EXPECT_FALSE(
      VMConfigParse(&entry, bad_mem, &config, nullptr, nullptr, problem));
  EXPECT_NE(std::strstr(problem, "memory_kb"), nullptr);

  char bad_speed[] = "speed=2x\n";
  EXPECT_FALSE(
      VMConfigParse(&entry, bad_speed, &config, nullptr, nullptr, problem));
  EXPECT_NE(std::strstr(problem, "speed"), nullptr);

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
  EXPECT_STREQ(VMConfigVideoAdapterName(Y_VIDEO_ADAPTER_CGA), "cga");
  EXPECT_STREQ(VMConfigVideoAdapterName(Y_VIDEO_ADAPTER_MDA), "mda");
  EXPECT_STREQ(VMConfigVideoAdapterLabel(Y_VIDEO_ADAPTER_CGA), "CGA");
  EXPECT_STREQ(VMConfigVideoAdapterLabel(Y_VIDEO_ADAPTER_MDA), "MDA");
  EXPECT_STREQ(VMConfigSpeedName(kVMSpeed1x), "1x");
  EXPECT_STREQ(VMConfigSpeedName(kVMSpeedMax), "max");
}

}  // namespace
