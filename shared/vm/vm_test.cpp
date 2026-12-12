#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/hdc.h"
#include "ff.h"
#include "shared/disk/harddisk.h"
#include "shared/fs/fatfs_test_disk.h"
#include "shared/fs/fs.h"
#include "shared/vm/floppy_session.h"
#include "shared/vm/vm_config.h"
#include "shared/vm/vm_list.h"
#include "shared/vm/vm_ops.h"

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

class VMTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fatfs_test::FormatFreshFat16Disk();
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

TEST_F(VMTest, ListReadsSortedVMsAndSkipsNonVMs) {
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
  VMListRead(&list);
  EXPECT_FALSE(list.is_truncated);
  ASSERT_EQ(list.num_vms, 2u);
  EXPECT_STREQ(list.vms[0].name, "ALPHA");
  EXPECT_STREQ(list.vms[1].name, "ZETA");

  EXPECT_EQ(VMListFind(&list, "alpha"), 0u);
  EXPECT_EQ(VMListFind(&list, "ZETA"), 1u);
  EXPECT_EQ(VMListFind(&list, "MISSING"), kVMListMaxVMs);

  VMConfig config = {};
  char problem[kVMProblemLength + 1] = {};
  ASSERT_TRUE(VMConfigRead(&list.vms[0], &config, nullptr, nullptr, problem));
  EXPECT_EQ(config.speed, kVMSpeedMax);
  EXPECT_EQ(config.memory_kb, 640u);
}

TEST_F(VMTest, ListTruncatesPastMaxVMs) {
  for (int i = 0; i < kVMListMaxVMs + 2; ++i) {
    char dir[32];
    char cfg[48];
    std::snprintf(dir, sizeof(dir), "yax86/vm/VM%02d", i);
    std::snprintf(cfg, sizeof(cfg), "yax86/vm/VM%02d/vm.cfg", i);
    ASSERT_EQ(f_mkdir(dir), FR_OK);
    WriteFile(cfg, "");
  }

  VMList list = {};
  VMListRead(&list);
  EXPECT_EQ(list.num_vms, kVMListMaxVMs);
  EXPECT_TRUE(list.is_truncated);
}

TEST_F(VMTest, SaveDriveUpdatesAndClearsVMConfig) {
  ASSERT_EQ(f_mkdir("yax86/vm/DOS"), FR_OK);
  WriteFile("yax86/vm/DOS/vm.cfg", "memory_kb=640\n");

  VMEntry entry = {};
  std::strcpy(entry.name, "DOS");
  std::strcpy(entry.path, "yax86/vm/DOS/vm.cfg");
  VMConfig config = {};
  char problem[kVMProblemLength + 1] = {};
  ASSERT_TRUE(VMConfigRead(&entry, &config, nullptr, nullptr, problem));

  ASSERT_TRUE(VMConfigSaveDrive(
      &config, kVMDriveFD1, "yax86/images/disk01.img", problem));
  VMConfig reloaded = {};
  ASSERT_TRUE(VMConfigRead(&entry, &reloaded, nullptr, nullptr, problem));
  EXPECT_STREQ(reloaded.drives[kVMDriveFD1], "yax86/images/disk01.img");

  ASSERT_TRUE(VMConfigSaveDrive(&config, kVMDriveFD1, "", problem));
  ASSERT_TRUE(VMConfigRead(&entry, &reloaded, nullptr, nullptr, problem));
  EXPECT_STREQ(reloaded.drives[kVMDriveFD1], "");
}

struct FloppySessionTestContext {
  DiskImageStatus card_status = kDiskImageOpen;
  std::vector<std::string> messages;
};

DiskImageStatus TestCardStatus(void* context) {
  return static_cast<FloppySessionTestContext*>(context)->card_status;
}

void TestPostMessage(void* context, const char* message) {
  static_cast<FloppySessionTestContext*>(context)->messages.emplace_back(
      message);
}

uint64_t ZeroClock(void) { return 0; }

TEST_F(VMTest, FloppySessionInsertsBlocksDuplicatesEjectsAndSaves) {
  ASSERT_EQ(f_mkdir("yax86/images"), FR_OK);
  ASSERT_EQ(f_mkdir("yax86/vm/DOS"), FR_OK);
  WriteFile("yax86/vm/DOS/vm.cfg", "memory_kb=640\nfd1=\nfd2=\n");

  uint8_t scratch[512];
  FSTransfer transfer = {};
  transfer.buffer = scratch;
  transfer.buffer_size = sizeof(scratch);
  transfer.total = YFDCFormatImageSizes[0];
  ASSERT_EQ(
      FSWriteZeros(
          "yax86/images/DISK1.IMG", YFDCFormatImageSizes[0], &transfer),
      FR_OK);

  VMEntry entry = {};
  std::strcpy(entry.name, "DOS");
  std::strcpy(entry.path, "yax86/vm/DOS/vm.cfg");
  VMConfig vm = {};
  char problem[kVMProblemLength + 1] = {};
  ASSERT_TRUE(VMConfigRead(&entry, &vm, nullptr, nullptr, problem));

  YFDCState fdc = {};
  YFDCInit(&fdc);

  FloppyDrives drives = {};
  const char* const paths[kNumFloppyDrives] = {"", ""};
  const YFDCDriveType types[kNumFloppyDrives] = {
      Y_FDC_DRIVE_TYPE_360KB, Y_FDC_DRIVE_TYPE_360KB};
  FloppyBuiltIn built_in = {};
  FloppyDrivesOpen(
      &drives, paths, types, built_in, false, kDiskImageOpen, ZeroClock,
      nullptr);
  FloppyDrivesAttachDisks(&drives, &fdc);

  FloppySessionTestContext ctx = {};
  FloppySession session = {
      .drives = &drives,
      .fdc = &fdc,
      .vm = &vm,
      .context = &ctx,
      .card_status = TestCardStatus,
      .post_message = TestPostMessage,
      .logger = nullptr,
      .disk_log_module = nullptr,
      .system_log_module = nullptr,
  };

  // Insert DISK1.IMG into FD1 -> opens, announces, and persists to vm.cfg.
  FloppySessionInsert(&session, kFloppyDriveA, "yax86/images/DISK1.IMG");
  ASSERT_FALSE(ctx.messages.empty());
  EXPECT_EQ(ctx.messages.back(), "Inserted DISK1.IMG in FD1");
  EXPECT_EQ(
      FloppyDrivesGetImage(&drives, kFloppyDriveA)->status, kDiskImageOpen);
  EXPECT_STREQ(vm.drives[kVMDriveFD1], "yax86/images/DISK1.IMG");

  VMConfig reloaded = {};
  ASSERT_TRUE(VMConfigRead(&entry, &reloaded, nullptr, nullptr, problem));
  EXPECT_STREQ(reloaded.drives[kVMDriveFD1], "yax86/images/DISK1.IMG");

  // Inserting the same image into FD2 is refused without modifying FD2.
  FloppySessionInsert(&session, kFloppyDriveB, "yax86/images/DISK1.IMG");
  EXPECT_EQ(ctx.messages.back(), "DISK1.IMG is already in FD1");
  EXPECT_EQ(
      FloppyDrivesGetImage(&drives, kFloppyDriveB)->status, kDiskImageEjected);

  // Eject FD1 -> empties drive, announces, and clears fd1 in vm.cfg.
  FloppySessionEject(&session, kFloppyDriveA);
  EXPECT_EQ(ctx.messages.back(), "Ejected the disk from FD1");
  EXPECT_EQ(
      FloppyDrivesGetImage(&drives, kFloppyDriveA)->status, kDiskImageEjected);
  EXPECT_STREQ(vm.drives[kVMDriveFD1], "");
  ASSERT_TRUE(VMConfigRead(&entry, &reloaded, nullptr, nullptr, problem));
  EXPECT_STREQ(reloaded.drives[kVMDriveFD1], "");

  // Missing image fails cleanly and leaves vm.cfg cleared.
  FloppySessionInsert(&session, kFloppyDriveA, "yax86/images/MISSING.IMG");
  EXPECT_NE(
      ctx.messages.back().find("Could not insert MISSING.IMG"),
      std::string::npos);
  EXPECT_EQ(
      FloppyDrivesGetImage(&drives, kFloppyDriveA)->status, kDiskImageEjected);
}

struct BootDefaultStub {
  std::string value;
  bool should_fail = false;
};

bool SaveBootDefaultStub(
    const char* name, void* context, char problem[kVMProblemLength + 1]) {
  auto* stub = static_cast<BootDefaultStub*>(context);
  if (stub->should_fail) {
    std::snprintf(problem, kVMProblemLength + 1, "disk error");
    return false;
  }
  stub->value = name;
  return true;
}

TEST_F(VMTest, VMOpsCreateOnBlankCardAndRefusesInvalidInputs) {
  // Remove yax86/vm and yax86 so VMOpsCreate must create parent folders.
  ASSERT_EQ(f_unlink("yax86/vm"), FR_OK);
  ASSERT_EQ(f_unlink("yax86"), FR_OK);

  uint8_t scratch[512];
  FSTransfer transfer = {};
  transfer.buffer = scratch;
  transfer.buffer_size = sizeof(scratch);

  const VMOpsDrives drives = {
      .paths = {"", nullptr, "", nullptr},
      .blank_sizes = {Y_FDC_FORMAT_360KB_IMAGE_SIZE, 0, 0, 0},
      .floppy_types = {Y_FDC_DRIVE_TYPE_360KB, Y_FDC_DRIVE_TYPE_NONE},
  };
  const VMMachine machine = {
      .video_adapter = Y_VIDEO_ADAPTER_MDA,
      .memory_kb = 512,
      .speed = kVMSpeedMax,
  };
  VMEntry created = {};
  char problem[kVMProblemLength + 1] = {};

  // Invalid names are refused.
  EXPECT_EQ(
      VMOpsCreate("", &drives, &machine, &transfer, &created, problem),
      kVMOpsRefused);
  EXPECT_EQ(
      VMOpsCreate("CON", &drives, &machine, &transfer, &created, problem),
      kVMOpsRefused);
  EXPECT_EQ(
      VMOpsCreate(
          "TOOLONGNAME", &drives, &machine, &transfer, &created, problem),
      kVMOpsRefused);

  // Duplicate image in two drives is refused.
  const VMOpsDrives dup_drives = {
      .paths = {"yax86/disk.img", "yax86/disk.img", nullptr, nullptr},
      .blank_sizes = {0, 0, 0, 0},
      .floppy_types = {Y_FDC_DRIVE_TYPE_360KB, Y_FDC_DRIVE_TYPE_360KB},
  };
  EXPECT_EQ(
      VMOpsCreate("dos", &dup_drives, &machine, &transfer, &created, problem),
      kVMOpsRefused);
  EXPECT_NE(std::strstr(problem, "both FD1 and FD2"), nullptr);

  // Valid creation creates yax86/vm/DOS, blank fd1.img, and vm.cfg.
  ASSERT_EQ(
      VMOpsCreate("dos", &drives, &machine, &transfer, &created, problem),
      kVMOpsDone)
      << problem;
  EXPECT_STREQ(created.name, "DOS");
  EXPECT_TRUE(FSExists("yax86/vm/DOS/fd1.img"));

  VMConfig config = {};
  ASSERT_TRUE(VMConfigRead(&created, &config, nullptr, nullptr, problem))
      << problem;
  EXPECT_STREQ(config.drives[kVMDriveFD1], "yax86/vm/DOS/fd1.img");
  EXPECT_FALSE(config.is_present[kVMDriveFD2]);
  EXPECT_EQ(config.video_adapter, Y_VIDEO_ADAPTER_MDA);
  EXPECT_EQ(config.memory_kb, 512u);
  EXPECT_EQ(config.speed, kVMSpeedMax);

  // Duplicate VM name is refused.
  EXPECT_EQ(
      VMOpsCreate("DOS", &drives, &machine, &transfer, &created, problem),
      kVMOpsRefused);
}

TEST_F(VMTest, VMOpsEditCloneRenameDescribeAndDelete) {
  uint8_t scratch[512];
  FSTransfer transfer = {};
  transfer.buffer = scratch;
  transfer.buffer_size = sizeof(scratch);

  const VMOpsDrives initial_drives = {
      .paths = {"", nullptr, nullptr, nullptr},
      .blank_sizes = {1024, 0, 0, 0},
      .floppy_types = {Y_FDC_DRIVE_TYPE_360KB, Y_FDC_DRIVE_TYPE_NONE},
  };
  const VMMachine initial_machine = {
      .video_adapter = Y_VIDEO_ADAPTER_CGA,
      .memory_kb = 640,
      .speed = kVMSpeed1x,
  };
  VMEntry orig = {};
  char problem[kVMProblemLength + 1] = {};
  ASSERT_EQ(
      VMOpsCreate(
          "alpha", &initial_drives, &initial_machine, &transfer, &orig,
          problem),
      kVMOpsDone)
      << problem;

  // Edit: create a second blank FD1 (should allocate fd1_2.img) and update
  // speed.
  const VMOpsDrives edit_drives = {
      .paths = {"", nullptr, nullptr, nullptr},
      .blank_sizes = {2048, 0, 0, 0},
      .floppy_types = {Y_FDC_DRIVE_TYPE_720KB, Y_FDC_DRIVE_TYPE_NONE},
  };
  const VMMachine edit_machine = {
      .video_adapter = Y_VIDEO_ADAPTER_MDA,
      .memory_kb = 384,
      .speed = kVMSpeedMax,
  };
  ASSERT_EQ(
      VMOpsEdit(&orig, &edit_drives, &edit_machine, &transfer, problem),
      kVMOpsDone)
      << problem;
  EXPECT_TRUE(FSExists("yax86/vm/ALPHA/fd1_2.img"));
  VMConfig edited = {};
  ASSERT_TRUE(VMConfigRead(&orig, &edited, nullptr, nullptr, problem));
  EXPECT_STREQ(edited.drives[kVMDriveFD1], "yax86/vm/ALPHA/fd1_2.img");
  EXPECT_EQ(edited.floppy_types[0], Y_FDC_DRIVE_TYPE_720KB);
  EXPECT_EQ(edited.memory_kb, 384u);

  // Clone ALPHA -> BETA and verify its drive path is retargeted into BETA.
  VMEntry clone = {};
  ASSERT_EQ(
      VMOpsClone(&orig, "beta", &transfer, nullptr, nullptr, &clone, problem),
      kVMOpsDone)
      << problem;
  VMConfig clone_cfg = {};
  ASSERT_TRUE(VMConfigRead(&clone, &clone_cfg, nullptr, nullptr, problem));
  EXPECT_STREQ(clone_cfg.drives[kVMDriveFD1], "yax86/vm/BETA/fd1_2.img");

  // Make BETA also reference a file inside ALPHA and include an unknown key so
  // Describe & Rename test cross-VM references and ignored-key reporting.
  ASSERT_TRUE(VMConfigSaveDrive(
      &clone_cfg, kVMDriveFD2, "yax86/vm/ALPHA/fd1.img", problem));
  {
    FIL file;
    ASSERT_EQ(f_open(&file, clone.path, FA_OPEN_APPEND | FA_WRITE), FR_OK);
    UINT written = 0;
    const char extra[] = "future_key=1\n";
    ASSERT_EQ(
        f_write(&file, extra, static_cast<UINT>(sizeof(extra) - 1), &written),
        FR_OK);
    ASSERT_EQ(f_close(&file), FR_OK);
  }

  VMList list = {};
  VMListRead(&list);
  ASSERT_EQ(list.num_vms, 2u);

  std::vector<std::string> ignored_keys;
  auto record_ignored = [](const char* path, const char* key, const char* value,
                           void* context) {
    auto* list = static_cast<std::vector<std::string>*>(context);
    if (value == nullptr) {
      list->push_back(std::string(path) + ":" + key);
    } else {
      list->push_back(std::string(path) + ":" + key + "=" + value);
    }
  };

  VMOpsContents contents = {};
  VMOpsDescribe(&list, &orig, record_ignored, &ignored_keys, &contents);
  EXPECT_EQ(contents.num_files, 2u);
  EXPECT_EQ(contents.num_users, 1u);
  EXPECT_STREQ(contents.users[0], "BETA");
  ASSERT_EQ(ignored_keys.size(), 1u);
  EXPECT_EQ(ignored_keys[0], "yax86/vm/BETA/vm.cfg:future_key");

  // Rename ALPHA -> GAMMA: updates boot_default and retargets BETA's FD2.
  BootDefaultStub boot_default = {"ALPHA", false};
  VMOpsBootDefault hook = {
      .current = boot_default.value.c_str(),
      .save = SaveBootDefaultStub,
      .context = &boot_default,
  };
  VMEntry renamed = {};
  ignored_keys.clear();
  ASSERT_EQ(
      VMOpsRename(
          &list, &hook, &orig, "gamma", record_ignored, &ignored_keys, &renamed,
          problem),
      kVMOpsDone)
      << problem;
  EXPECT_EQ(ignored_keys.size(), 1u);
  EXPECT_EQ(boot_default.value, "GAMMA");
  EXPECT_FALSE(FSExists("yax86/vm/ALPHA"));
  EXPECT_TRUE(FSExists("yax86/vm/GAMMA/vm.cfg"));
  ASSERT_TRUE(VMConfigRead(&clone, &clone_cfg, nullptr, nullptr, problem));
  EXPECT_STREQ(clone_cfg.drives[kVMDriveFD2], "yax86/vm/GAMMA/fd1.img");

  // Delete GAMMA: removes folder and clears boot_default.
  hook.current = boot_default.value.c_str();
  ASSERT_TRUE(VMOpsDelete(&hook, &renamed, problem)) << problem;
  EXPECT_EQ(boot_default.value, "");
  EXPECT_FALSE(FSExists("yax86/vm/GAMMA"));
}

TEST_F(VMTest, DescribeAndRenameStillSeeDrivesAfterBadLine) {
  ASSERT_EQ(f_mkdir("yax86/vm/SRC"), FR_OK);
  ASSERT_EQ(f_mkdir("yax86/vm/OTHER"), FR_OK);
  WriteFile("yax86/vm/SRC/vm.cfg", "fd1=fd1.img\n");
  WriteFile("yax86/vm/SRC/fd1.img", "disk");
  WriteFile(
      "yax86/vm/OTHER/vm.cfg",
      "memory_kb=100\n"
      "not_a_pair\n"
      "fd1=../SRC/fd1.img\n");

  VMList list = {};
  VMListRead(&list);
  ASSERT_EQ(list.num_vms, 2u);

  VMEntry src = {};
  VMEntry other = {};
  ASSERT_TRUE(VMEntryMake("src", &src));
  ASSERT_TRUE(VMEntryMake("other", &other));

  VMOpsContents contents = {};
  VMOpsDescribe(&list, &src, nullptr, nullptr, &contents);
  EXPECT_EQ(contents.num_users, 1u);
  EXPECT_STREQ(contents.users[0], "OTHER");

  VMEntry renamed = {};
  char problem[kVMProblemLength + 1] = {};
  ASSERT_EQ(
      VMOpsRename(
          &list, nullptr, &src, "dst", nullptr, nullptr, &renamed, problem),
      kVMOpsDone)
      << problem;

  VMConfig other_cfg = {};
  EXPECT_FALSE(VMConfigRead(&other, &other_cfg, nullptr, nullptr, problem));
  EXPECT_STREQ(other_cfg.drives[kVMDriveFD1], "yax86/vm/DST/fd1.img");
}

TEST_F(VMTest, EditPreservesUnknownSpeedAndVideoAdapterUntilChanged) {
  ASSERT_EQ(f_mkdir("yax86/vm/CROSS"), FR_OK);
  WriteFile("yax86/vm/CROSS/fd1.img", "old");
  WriteFile("yax86/vm/CROSS/alt.img", "new");
  WriteFile(
      "yax86/vm/CROSS/vm.cfg",
      "fd1=fd1.img\n"
      "fd1_type=360k\n"
      "video_adapter=ega\n"
      "memory_kb=640\n"
      "speed=turbo\n");

  VMEntry entry = {};
  ASSERT_TRUE(VMEntryMake("cross", &entry));
  VMConfig read_cfg = {};
  char problem[kVMProblemLength + 1] = {};
  ASSERT_TRUE(VMConfigRead(&entry, &read_cfg, nullptr, nullptr, problem))
      << problem;
  EXPECT_TRUE(read_cfg.has_unknown_video_adapter);
  EXPECT_TRUE(read_cfg.has_unknown_speed);

  uint8_t buffer[512] = {};
  FSTransfer transfer = {.buffer = buffer, .buffer_size = sizeof(buffer)};
  VMOpsDrives drives = {};
  drives.paths[kVMDriveFD1] = "yax86/vm/CROSS/alt.img";
  drives.floppy_types[kVMDriveFD1] = Y_FDC_DRIVE_TYPE_360KB;
  VMMachine machine = {
      .video_adapter = read_cfg.video_adapter,
      .memory_kb = read_cfg.memory_kb,
      .speed = read_cfg.speed,
      .has_unknown_video_adapter = read_cfg.has_unknown_video_adapter,
      .has_unknown_speed = read_cfg.has_unknown_speed,
  };
  ASSERT_EQ(
      VMOpsEdit(&entry, &drives, &machine, &transfer, problem), kVMOpsDone)
      << problem;

  // Read raw vm.cfg back: drive updated, both unknown lines kept byte for byte.
  FIL file;
  ASSERT_EQ(f_open(&file, entry.path, FA_READ), FR_OK);
  char raw[256] = {};
  UINT bytes_read = 0;
  ASSERT_EQ(f_read(&file, raw, sizeof(raw) - 1, &bytes_read), FR_OK);
  ASSERT_EQ(f_close(&file), FR_OK);
  raw[bytes_read] = '\0';
  EXPECT_NE(std::strstr(raw, "fd1=alt.img\n"), nullptr);
  EXPECT_NE(std::strstr(raw, "video_adapter=ega\n"), nullptr);
  EXPECT_NE(std::strstr(raw, "speed=turbo\n"), nullptr);

  // A second edit that explicitly picks a speed writes it, while keeping
  // video_adapter=ega intact.
  machine.speed = kVMSpeed1x;
  machine.has_unknown_speed = false;
  ASSERT_EQ(
      VMOpsEdit(&entry, &drives, &machine, &transfer, problem), kVMOpsDone)
      << problem;
  ASSERT_EQ(f_open(&file, entry.path, FA_READ), FR_OK);
  ASSERT_EQ(f_read(&file, raw, sizeof(raw) - 1, &bytes_read), FR_OK);
  ASSERT_EQ(f_close(&file), FR_OK);
  raw[bytes_read] = '\0';
  EXPECT_NE(std::strstr(raw, "video_adapter=ega\n"), nullptr);
  EXPECT_NE(std::strstr(raw, "speed=1x\n"), nullptr);
  EXPECT_EQ(std::strstr(raw, "speed=turbo"), nullptr);
}

TEST_F(VMTest, BlankHardDiskContiguousCreationAndFreeSpaceCheck) {
  uint8_t scratch[4096];
  FSTransfer transfer = {.buffer = scratch, .buffer_size = sizeof(scratch)};

  const VMMachine machine = {
      .video_adapter = Y_VIDEO_ADAPTER_CGA,
      .memory_kb = 640,
      .speed = kVMSpeed1x,
  };
  VMEntry created = {};
  char problem[kVMProblemLength + 1] = {};

  // A 20MB blank disk exceeds the 16MB FAT16 test disk and is refused before
  // creating the VM folder.
  const VMOpsDrives too_big = {
      .paths = {"", nullptr, "", nullptr},
      .blank_sizes = {0, 0, HardDiskBlankSizeForMB(20), 0},
      .floppy_types = {Y_FDC_DRIVE_TYPE_360KB, Y_FDC_DRIVE_TYPE_NONE},
  };
  EXPECT_EQ(
      VMOpsCreate("BIG", &too_big, &machine, &transfer, &created, problem),
      kVMOpsRefused);
  EXPECT_NE(std::strstr(problem, "Not enough space"), nullptr);
  EXPECT_FALSE(FSExists("yax86/vm/BIG"));

  // A 2MB blank disk fits on the 16MB test disk and zeroes its first cylinder.
  const uint32_t size_2mb = HardDiskBlankSizeForMB(2);
  const VMOpsDrives fits = {
      .paths = {"", nullptr, "", nullptr},
      .blank_sizes = {0, 0, size_2mb, 0},
      .floppy_types = {Y_FDC_DRIVE_TYPE_360KB, Y_FDC_DRIVE_TYPE_NONE},
  };
  ASSERT_EQ(
      VMOpsCreate("SMALL", &fits, &machine, &transfer, &created, problem),
      kVMOpsDone)
      << problem;
  uint32_t actual_size = 0;
  ASSERT_TRUE(FSFileSize("yax86/vm/SMALL/hd1.img", &actual_size));
  EXPECT_EQ(actual_size, size_2mb);
  EXPECT_EQ(transfer.done, size_2mb);

  YHDCDriveGeometry geom = {};
  ASSERT_TRUE(YHDCGeometryForSize(size_2mb, &geom));
  const uint32_t first_cyl = YHDCGeometryCylinderSize(&geom);
  FIL file;
  ASSERT_EQ(f_open(&file, "yax86/vm/SMALL/hd1.img", FA_READ), FR_OK);
  std::vector<uint8_t> cyl_data(first_cyl);
  UINT read = 0;
  ASSERT_EQ(
      f_read(&file, cyl_data.data(), static_cast<UINT>(cyl_data.size()), &read),
      FR_OK);
  ASSERT_EQ(f_close(&file), FR_OK);
  ASSERT_EQ(read, cyl_data.size());
  for (uint8_t byte : cyl_data) {
    ASSERT_EQ(byte, 0u);
  }

  // Editing to add a 20MB HD2 is also refused without modifying vm.cfg.
  const VMOpsDrives edit_too_big = {
      .paths = {"", nullptr, "yax86/vm/SMALL/hd1.img", ""},
      .blank_sizes = {0, 0, 0, HardDiskBlankSizeForMB(20)},
      .floppy_types = {Y_FDC_DRIVE_TYPE_360KB, Y_FDC_DRIVE_TYPE_NONE},
  };
  EXPECT_EQ(
      VMOpsEdit(&created, &edit_too_big, &machine, &transfer, problem),
      kVMOpsRefused);
  EXPECT_NE(std::strstr(problem, "Not enough space"), nullptr);
  EXPECT_FALSE(FSExists("yax86/vm/SMALL/hd2.img"));
}

TEST_F(VMTest, CloneAndDeleteVMFolderWithLongFilenames) {
  ASSERT_EQ(f_mkdir("yax86/vm/ORIG"), FR_OK);
  ASSERT_EQ(f_mkdir("yax86/vm/ORIG/Extra Saves Folder"), FR_OK);

  const std::string long_floppy =
      "Prince of Persia (1990)(Broderbund Software)(Disk 1 of 2).img";
  const std::string long_nested = "My Saved Game Notes #1 (Backup Copy).txt";
  WriteFile(("yax86/vm/ORIG/" + long_floppy).c_str(), "floppy-bytes");
  WriteFile(
      ("yax86/vm/ORIG/Extra Saves Folder/" + long_nested).c_str(),
      "nested-bytes");
  const std::string cfg =
      "fd1=\"" + long_floppy + "\"\nfd1_type=360k\nmemory_kb=640\n";
  WriteFile("yax86/vm/ORIG/vm.cfg", cfg.c_str());

  VMEntry orig = {};
  ASSERT_TRUE(VMEntryMake("ORIG", &orig));
  VMList list = {};
  VMListRead(&list);

  // VMOpsDescribe shortens long filenames into VMOpsContents.files.
  VMOpsContents contents = {};
  VMOpsDescribe(&list, &orig, nullptr, nullptr, &contents);
  EXPECT_EQ(contents.num_files, 2u);

  // Clone copies the long-named floppy and nested subfolder file, and preserves
  // the quoted long filename in the clone's vm.cfg.
  uint8_t buffer[512] = {};
  FSTransfer transfer = {.buffer = buffer, .buffer_size = sizeof(buffer)};
  VMEntry clone = {};
  char problem[kVMProblemLength + 1] = {};
  ASSERT_EQ(
      VMOpsClone(&orig, "COPY", &transfer, nullptr, nullptr, &clone, problem),
      kVMOpsDone)
      << problem;
  EXPECT_EQ(
      fatfs_test::ReadFile(("yax86/vm/COPY/" + long_floppy).c_str()),
      "floppy-bytes");
  EXPECT_EQ(
      fatfs_test::ReadFile(
          ("yax86/vm/COPY/Extra Saves Folder/" + long_nested).c_str()),
      "nested-bytes");

  VMConfig clone_cfg = {};
  ASSERT_TRUE(VMConfigRead(&clone, &clone_cfg, nullptr, nullptr, problem))
      << problem;
  EXPECT_EQ(
      std::string(clone_cfg.drives[kVMDriveFD1]),
      "yax86/vm/COPY/" + long_floppy);

  // Deleting the clone removes all long-named files, nested folders, and the
  // VM folder itself.
  ASSERT_TRUE(VMOpsDelete(nullptr, &clone, problem)) << problem;
  EXPECT_FALSE(FSExists("yax86/vm/COPY"));
  EXPECT_TRUE(FSExists(("yax86/vm/ORIG/" + long_floppy).c_str()));
}

}  // namespace
