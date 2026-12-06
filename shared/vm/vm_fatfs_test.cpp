#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>

#include "ff.h"
#include "shared/fs/fatfs_test_disk.h"
#include "shared/vm/vm_config_fatfs.h"
#include "shared/vm/vm_list_fatfs.h"

namespace {

void WriteFile(const char* path, const char* content) {
  FIL file;
  ASSERT_EQ(f_open(&file, path, FA_CREATE_ALWAYS | FA_WRITE), FR_OK);
  UINT written = 0;
  const UINT length = static_cast<UINT>(std::strlen(content));
  ASSERT_EQ(f_write(&file, content, length, &written), FR_OK);
  ASSERT_EQ(written, length);
  ASSERT_EQ(f_close(&file), FR_OK);
}

class VMFatFsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fatfs_test::FormatFreshFat12Disk();
    ASSERT_EQ(f_mount(&volume_, "", 1), FR_OK);
    ASSERT_EQ(f_mkdir("yax86"), FR_OK);
    ASSERT_EQ(f_mkdir("yax86/vm"), FR_OK);
  }

  void TearDown() override {
    f_mount(nullptr, "", 0);
    fatfs_test::EjectDisk();
  }

  FATFS volume_{};
};

TEST_F(VMFatFsTest, ListReadsSortedVMsAndSkipsNonVMs) {
  // Valid VMs in unsorted order.
  ASSERT_EQ(f_mkdir("yax86/vm/ZETA"), FR_OK);
  WriteFile("yax86/vm/ZETA/vm.cfg", "memory_kb=256\n");
  ASSERT_EQ(f_mkdir("yax86/vm/ALPHA"), FR_OK);
  WriteFile("yax86/vm/ALPHA/vm.cfg", "speed=max\n");

  // Folder without vm.cfg must be skipped.
  ASSERT_EQ(f_mkdir("yax86/vm/NOCFG"), FR_OK);
  // Folder where vm.cfg is itself a directory must be skipped.
  ASSERT_EQ(f_mkdir("yax86/vm/DIRCFG"), FR_OK);
  ASSERT_EQ(f_mkdir("yax86/vm/DIRCFG/vm.cfg"), FR_OK);
  // Plain file in yax86/vm must be skipped.
  WriteFile("yax86/vm/README.TXT", "not a vm\n");

  VMList list = {};
  VMListFatFsRead(&list);
  EXPECT_FALSE(list.is_truncated);
  ASSERT_EQ(list.num_vms, 2u);
  EXPECT_STREQ(list.vms[0].name, "ALPHA");
  EXPECT_STREQ(list.vms[1].name, "ZETA");

  EXPECT_EQ(VMListFind(&list, "alpha"), 0u);
  EXPECT_EQ(VMListFind(&list, "ZETA"), 1u);
  EXPECT_EQ(VMListFind(&list, "MISSING"), kVMListMaxVMs);

  VMConfig config = {};
  char problem[kVMProblemLength + 1] = {};
  ASSERT_TRUE(
      VMConfigFatFsRead(&list.vms[0], &config, nullptr, nullptr, problem));
  EXPECT_EQ(config.speed, kVMSpeedMax);
  EXPECT_EQ(config.memory_kb, 640u);
}

TEST_F(VMFatFsTest, ListTruncatesPastMaxVMs) {
  for (int i = 0; i < kVMListMaxVMs + 2; ++i) {
    char dir[32];
    char cfg[48];
    std::snprintf(dir, sizeof(dir), "yax86/vm/VM%02d", i);
    std::snprintf(cfg, sizeof(cfg), "yax86/vm/VM%02d/vm.cfg", i);
    ASSERT_EQ(f_mkdir(dir), FR_OK);
    WriteFile(cfg, "");
  }

  VMList list = {};
  VMListFatFsRead(&list);
  EXPECT_EQ(list.num_vms, kVMListMaxVMs);
  EXPECT_TRUE(list.is_truncated);
}

TEST_F(VMFatFsTest, SaveDriveUpdatesAndClearsVMConfig) {
  ASSERT_EQ(f_mkdir("yax86/vm/DOS"), FR_OK);
  WriteFile("yax86/vm/DOS/vm.cfg", "memory_kb=640\n");

  VMEntry entry = {};
  std::strcpy(entry.name, "DOS");
  std::strcpy(entry.path, "yax86/vm/DOS/vm.cfg");
  VMConfig config = {};
  char problem[kVMProblemLength + 1] = {};
  ASSERT_TRUE(VMConfigFatFsRead(&entry, &config, nullptr, nullptr, problem));

  ASSERT_TRUE(VMConfigFatFsSaveDrive(
      &config, kVMDriveFD1, "yax86/images/disk01.img", problem));
  VMConfig reloaded = {};
  ASSERT_TRUE(VMConfigFatFsRead(&entry, &reloaded, nullptr, nullptr, problem));
  EXPECT_STREQ(reloaded.drives[kVMDriveFD1], "yax86/images/disk01.img");

  ASSERT_TRUE(VMConfigFatFsSaveDrive(&config, kVMDriveFD1, "", problem));
  ASSERT_TRUE(VMConfigFatFsRead(&entry, &reloaded, nullptr, nullptr, problem));
  EXPECT_STREQ(reloaded.drives[kVMDriveFD1], "");
}

}  // namespace
