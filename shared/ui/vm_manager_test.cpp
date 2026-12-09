#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "ff.h"
#include "shared/disk/hard_disk_geometry.h"
#include "shared/fs/fatfs_test_disk.h"
#include "shared/fs/fs.h"
#include "shared/ui/browser_screen.h"
#include "shared/ui/screen.h"
#include "shared/ui/ui_hints.h"
#include "shared/ui/vm_config_screen.h"
#include "shared/ui/vm_manager_screen.h"
#include "shared/vm/vm_config.h"

namespace {

std::string RowText(const BoxTextRow& row, uint8_t columns) {
  return std::string(reinterpret_cast<const char*>(row.chars), columns);
}

void PressKey(ScreenStack* stack, UIKey key, char character = '\0') {
  ASSERT_TRUE(ScreenStackHandleKey(
      stack,
      UIKeyEvent{.key = key, .is_pressed = true, .character = character}));
}

void TypeText(ScreenStack* stack, const char* text) {
  for (const char* p = text; *p != '\0'; ++p) {
    PressKey(stack, kUIKeyChar, *p);
  }
}

struct ManagerTestContext {
  char boot_default[kVMNameLength + 1] = {};
  std::vector<std::string> problems;
  int progress_calls = 0;
  uint64_t last_done = 0;
  uint64_t last_total = 0;
};

bool SaveBootDefault(
    const char* name, void* context, char problem[kVMProblemLength + 1]) {
  (void)problem;
  auto* ctx = static_cast<ManagerTestContext*>(context);
  std::snprintf(ctx->boot_default, sizeof(ctx->boot_default), "%s", name);
  return true;
}

void RecordProblem(const char* problem, void* context) {
  static_cast<ManagerTestContext*>(context)->problems.emplace_back(problem);
}

void RecordProgress(
    const char* title, const char* what, uint64_t done, uint64_t total,
    void* context) {
  auto* ctx = static_cast<ManagerTestContext*>(context);
  ++ctx->progress_calls;
  ctx->last_done = done;
  ctx->last_total = total;
  Box box = {};
  VMManagerFormatProgressBox(&box, title, what, done, total);
  EXPECT_GT(box.rows, 0u);
}

class VMManagerTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fatfs_test::FormatFreshFat16Disk();
    ASSERT_EQ(f_mount(&volume_, "", 1), FR_OK);
    BrowserScreenSetStorage(&browser_, nullptr);
  }

  void TearDown() override {
    f_mount(nullptr, "", 0);
    fatfs_test::EjectDisk();
  }

  FATFS volume_{};
  FileBrowser browser_{};
};

TEST_F(VMManagerTest, CreateConfigureRenameCloneAndDeleteFlow) {
  VMList vms = {};
  uint8_t copy_buffer[4096];
  std::memset(copy_buffer, 0xAA, sizeof(copy_buffer));
  ManagerTestContext ctx = {};
  std::strcpy(ctx.boot_default, "DOS");

  const VMManagerConfig cfg = {
      .vms = &vms,
      .copy_buffer = copy_buffer,
      .copy_buffer_size = sizeof(copy_buffer),
      .direct_memory_limit_bytes = Y_PLATFORM_MAX_CONVENTIONAL_MEMORY_SIZE,
      .context = &ctx,
      .refresh_vms = nullptr,
      .boot_default = ctx.boot_default,
      .save_boot_default = SaveBootDefault,
      .now_us = nullptr,
      .set_problem = RecordProblem,
      .draw_progress = RecordProgress,
      .logger = nullptr,
      .log_module = nullptr,
  };

  ScreenStack stack = {};
  ASSERT_TRUE(ScreenStackShow(&stack, VMManagerScreenOpen(&cfg)));
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_manager");
  EXPECT_STREQ(ScreenStackHint(&stack), UIHintText(kUIHintList));

  // Only row on a blank card is "New VM"; Enter opens vm_create.
  PressKey(&stack, kUIKeyEnter);
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_create");
  EXPECT_STREQ(ScreenStackHint(&stack), UIHintText(kUIHintFormName));

  // Type name "dos", move to HD1 (Memory, Video, Speed, FD1, FD2, HD1) and
  // disable HD1 so creation is fast, then add a blank 360KB floppy in FD1.
  TypeText(&stack, "dos");
  PressKey(&stack, kUIKeyDown);  // Memory
  EXPECT_STREQ(ScreenStackHint(&stack), UIHintText(kUIHintForm));
  PressKey(&stack, kUIKeyDown);  // Video adapter
  PressKey(&stack, kUIKeyDown);  // Speed
  PressKey(&stack, kUIKeyDown);  // FD1
  PressKey(&stack, kUIKeyEnter);
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_drive_config");
  // Row 0: Drive type, Row 1: Empty (selected), Row 2: New floppy image (360KB)
  PressKey(&stack, kUIKeyDown);
  PressKey(&stack, kUIKeyEnter);
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_create");

  // Move to HD1 (skip FD2) and set to Disabled (row 0).
  PressKey(&stack, kUIKeyDown);  // FD2
  PressKey(&stack, kUIKeyDown);  // HD1
  PressKey(&stack, kUIKeyEnter);
  // Default selection is New disk image (row 1); move up to Disabled.
  PressKey(&stack, kUIKeyUp);
  PressKey(&stack, kUIKeyEnter);
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_create");

  // Move to Create (skip HD2) and confirm.
  PressKey(&stack, kUIKeyDown);  // HD2
  PressKey(&stack, kUIKeyDown);  // Create
  PressKey(&stack, kUIKeyEnter);

  // Back on vm_manager with DOS created and selected; copy buffer zeroed.
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_manager");
  ASSERT_EQ(vms.num_vms, 1u);
  EXPECT_STREQ(vms.vms[0].name, "DOS");
  EXPECT_GT(ctx.progress_calls, 0);
  EXPECT_EQ(ctx.last_done, Y_FDC_FORMAT_360KB_IMAGE_SIZE);
  EXPECT_EQ(ctx.last_total, Y_FDC_FORMAT_360KB_IMAGE_SIZE);
  for (uint8_t byte : copy_buffer) {
    ASSERT_EQ(byte, 0u);
  }

  // Open DOS -> VMScreen, draw summary, open Clone (row 2).
  PressKey(&stack, kUIKeyEnter);
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm");
  Box box = {};
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  EXPECT_NE(RowText(box.text[2], box.columns).find("640K"), std::string::npos);

  PressKey(&stack, kUIKeyDown);  // Rename
  PressKey(&stack, kUIKeyDown);  // Clone
  PressKey(&stack, kUIKeyEnter);
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_name");
  EXPECT_STREQ(ScreenStackHint(&stack), UIHintText(kUIHintClone));
  // Prefilled with DOS_2; press Enter to clone.
  PressKey(&stack, kUIKeyEnter);
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_manager");
  ASSERT_EQ(vms.num_vms, 2u);
  EXPECT_STREQ(vms.vms[0].name, "DOS");
  EXPECT_STREQ(vms.vms[1].name, "DOS_2");

  // DOS_2 is currently selected; move up to DOS, open it, Rename -> WORK.
  PressKey(&stack, kUIKeyUp);
  PressKey(&stack, kUIKeyEnter);
  PressKey(&stack, kUIKeyDown);  // Rename
  PressKey(&stack, kUIKeyEnter);
  EXPECT_STREQ(ScreenStackHint(&stack), UIHintText(kUIHintRename));
  PressKey(&stack, kUIKeyBackspace);
  PressKey(&stack, kUIKeyBackspace);
  PressKey(&stack, kUIKeyBackspace);
  TypeText(&stack, "work");
  PressKey(&stack, kUIKeyEnter);
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_manager");
  EXPECT_STREQ(ctx.boot_default, "WORK");
  ASSERT_EQ(vms.num_vms, 2u);
  EXPECT_STREQ(vms.vms[0].name, "DOS_2");
  EXPECT_STREQ(vms.vms[1].name, "WORK");

  // WORK is selected; open it and Delete -> confirms and clears boot_default.
  PressKey(&stack, kUIKeyEnter);
  PressKey(&stack, kUIKeyUp);  // Wrap to Delete
  PressKey(&stack, kUIKeyEnter);
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_delete");
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  EXPECT_NE(
      RowText(box.text[2], box.columns).find("Delete WORK?"),
      std::string::npos);
  PressKey(&stack, kUIKeyDown);  // Delete
  PressKey(&stack, kUIKeyEnter);
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_manager");
  ASSERT_EQ(vms.num_vms, 1u);
  EXPECT_STREQ(vms.vms[0].name, "DOS_2");
  EXPECT_STREQ(ctx.boot_default, "");
  EXPECT_TRUE(ctx.problems.empty());
}

TEST_F(VMManagerTest, ConfigureSavePreservesUnknownValuesUntilChosen) {
  ASSERT_EQ(f_mkdir("yax86"), FR_OK);
  ASSERT_EQ(f_mkdir("yax86/vm"), FR_OK);
  ASSERT_EQ(f_mkdir("yax86/vm/OTHER"), FR_OK);
  {
    FIL file;
    ASSERT_EQ(
        f_open(&file, "yax86/vm/OTHER/vm.cfg", FA_CREATE_ALWAYS | FA_WRITE),
        FR_OK);
    const char* cfg =
        "fd1=\"\"\n"
        "video_adapter=ega\n"
        "memory_kb=640\n"
        "speed=turbo\n";
    UINT written = 0;
    ASSERT_EQ(f_write(&file, cfg, (UINT)std::strlen(cfg), &written), FR_OK);
    ASSERT_EQ(f_close(&file), FR_OK);
  }

  VMList vms = {};
  VMListRead(&vms);
  ASSERT_EQ(vms.num_vms, 1u);

  ManagerTestContext ctx = {};
  uint8_t copy_buffer[512] = {};
  const VMManagerConfig config = {
      .vms = &vms,
      .copy_buffer = copy_buffer,
      .copy_buffer_size = sizeof(copy_buffer),
      .direct_memory_limit_bytes = 640u * 1024u,
      .context = &ctx,
      .refresh_vms = nullptr,
      .boot_default = ctx.boot_default,
      .save_boot_default = SaveBootDefault,
      .now_us = nullptr,
      .set_problem = RecordProblem,
      .draw_progress = RecordProgress,
      .logger = nullptr,
      .log_module = nullptr,
  };
  VMManager manager = {.config = config};
  ScreenStack stack = {};
  ASSERT_TRUE(ScreenStackShow(&stack, VMConfigScreenOpenExisting(&manager, 0)));
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_configure");

  // Open Speed (Memory -> Video adapter -> Speed), press Esc (do not choose),
  // then move down to Save (FD1 -> FD2 -> HD1 -> HD2 -> Save) and save.
  PressKey(&stack, kUIKeyDown);  // Video adapter
  PressKey(&stack, kUIKeyDown);  // Speed
  PressKey(&stack, kUIKeyEnter);
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_speed");
  PressKey(&stack, kUIKeyEsc);
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_configure");
  for (int i = 0; i < 5; ++i) {
    PressKey(&stack, kUIKeyDown);
  }
  PressKey(&stack, kUIKeyEnter);  // Save
  EXPECT_FALSE(ScreenStackIsOpen(&stack));

  auto read_raw = []() {
    FIL file;
    EXPECT_EQ(f_open(&file, "yax86/vm/OTHER/vm.cfg", FA_READ), FR_OK);
    char buf[256] = {};
    UINT n = 0;
    EXPECT_EQ(f_read(&file, buf, sizeof(buf) - 1, &n), FR_OK);
    EXPECT_EQ(f_close(&file), FR_OK);
    return std::string(buf, n);
  };
  std::string after_first = read_raw();
  EXPECT_NE(after_first.find("video_adapter=ega\n"), std::string::npos);
  EXPECT_NE(after_first.find("speed=turbo\n"), std::string::npos);

  // Re-open Configure, open Speed, explicitly select 4.77MHz (the default!),
  // and save: speed=1x is now written while video_adapter=ega stays intact.
  ASSERT_TRUE(ScreenStackShow(&stack, VMConfigScreenOpenExisting(&manager, 0)));
  PressKey(&stack, kUIKeyDown);   // Video adapter
  PressKey(&stack, kUIKeyDown);   // Speed
  PressKey(&stack, kUIKeyEnter);  // Open Speed
  PressKey(&stack, kUIKeyEnter);  // Explicitly pick 4.77MHz
  for (int i = 0; i < 5; ++i) {
    PressKey(&stack, kUIKeyDown);
  }
  PressKey(&stack, kUIKeyEnter);  // Save
  EXPECT_FALSE(ScreenStackIsOpen(&stack));

  std::string after_second = read_raw();
  EXPECT_NE(after_second.find("video_adapter=ega\n"), std::string::npos);
  EXPECT_NE(after_second.find("speed=1x\n"), std::string::npos);
  EXPECT_EQ(after_second.find("speed=turbo"), std::string::npos);
}

TEST_F(VMManagerTest, HardDiskSizeEntryDefaultsValidatesAndCreates) {
  VMList vms = {};
  uint8_t copy_buffer[4096] = {};
  ManagerTestContext ctx = {};
  const VMManagerConfig cfg = {
      .vms = &vms,
      .copy_buffer = copy_buffer,
      .copy_buffer_size = sizeof(copy_buffer),
      .direct_memory_limit_bytes = Y_PLATFORM_MAX_CONVENTIONAL_MEMORY_SIZE,
      .context = &ctx,
      .refresh_vms = nullptr,
      .boot_default = ctx.boot_default,
      .save_boot_default = SaveBootDefault,
      .now_us = nullptr,
      .set_problem = RecordProblem,
      .draw_progress = RecordProgress,
      .logger = nullptr,
      .log_module = nullptr,
  };

  ScreenStack stack = {};
  ASSERT_TRUE(ScreenStackShow(&stack, VMManagerScreenOpen(&cfg)));
  PressKey(&stack, kUIKeyEnter);  // New VM
  ASSERT_STREQ(ScreenStackPageName(&stack), "vm_create");

  // Default New VM shows "new 20MB image" for HD1.
  Box box = {};
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  bool found_default_20mb = false;
  for (uint8_t r = 0; r < box.rows; ++r) {
    if (RowText(box.text[r], box.columns).find("new 20MB image") !=
        std::string::npos) {
      found_default_20mb = true;
    }
  }
  EXPECT_TRUE(found_default_20mb);

  // Type name "hdtest", try creating with 20MB default on the 16MB test disk ->
  // refused with a free-space problem while staying on vm_create.
  TypeText(&stack, "hdtest");
  for (int i = 0; i < 8; ++i) {
    PressKey(&stack, kUIKeyDown);  // Move to Create
  }
  PressKey(&stack, kUIKeyEnter);
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_create");
  ASSERT_FALSE(ctx.problems.empty());
  EXPECT_NE(ctx.problems.back().find("Not enough space"), std::string::npos);
  ctx.problems.clear();

  // Move up to HD1 (Create -> HD2 -> HD1), open drive config, open New disk
  // image size entry screen.
  PressKey(&stack, kUIKeyUp);  // HD2
  PressKey(&stack, kUIKeyUp);  // HD1
  PressKey(&stack, kUIKeyEnter);
  ASSERT_STREQ(ScreenStackPageName(&stack), "vm_drive_config");
  // Default selection is New disk image (row 1); Enter opens size screen.
  PressKey(&stack, kUIKeyEnter);
  ASSERT_STREQ(ScreenStackPageName(&stack), "vm_hard_disk_size");
  EXPECT_STREQ(ScreenStackHint(&stack), UIHintText(kUIHintConfirm));

  // Prefilled with "20"; letters are ignored, invalid values are refused.
  TypeText(&stack, "a");
  PressKey(&stack, kUIKeyBackspace);
  PressKey(&stack, kUIKeyBackspace);
  // Empty input is refused.
  PressKey(&stack, kUIKeyEnter);
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_hard_disk_size");
  ASSERT_FALSE(ctx.problems.empty());
  // Below minimum (1) is refused.
  TypeText(&stack, "1");
  PressKey(&stack, kUIKeyEnter);
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_hard_disk_size");
  // Above maximum (505) is refused.
  PressKey(&stack, kUIKeyBackspace);
  TypeText(&stack, "505");
  PressKey(&stack, kUIKeyEnter);
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_hard_disk_size");
  // Esc cancels back to vm_drive_config without changing HD1's 20MB choice.
  PressKey(&stack, kUIKeyEsc);
  ASSERT_STREQ(ScreenStackPageName(&stack), "vm_drive_config");

  // Re-open New disk image, type "2", confirm -> back on vm_create with
  // "new 2MB image".
  PressKey(&stack, kUIKeyEnter);
  ASSERT_STREQ(ScreenStackPageName(&stack), "vm_hard_disk_size");
  PressKey(&stack, kUIKeyBackspace);
  PressKey(&stack, kUIKeyBackspace);
  TypeText(&stack, "2");
  PressKey(&stack, kUIKeyEnter);
  ASSERT_STREQ(ScreenStackPageName(&stack), "vm_create");
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  bool found_2mb = false;
  for (uint8_t r = 0; r < box.rows; ++r) {
    if (RowText(box.text[r], box.columns).find("new 2MB image") !=
        std::string::npos) {
      found_2mb = true;
    }
  }
  EXPECT_TRUE(found_2mb);

  // Move to Create (HD1 -> HD2 -> Create) and confirm: creates cylinder-rounded
  // 2MB image.
  ctx.problems.clear();
  PressKey(&stack, kUIKeyDown);  // HD2
  PressKey(&stack, kUIKeyDown);  // Create
  PressKey(&stack, kUIKeyEnter);
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_manager");
  EXPECT_TRUE(ctx.problems.empty());
  ASSERT_EQ(vms.num_vms, 1u);
  EXPECT_STREQ(vms.vms[0].name, "HDTEST");
  uint32_t size = 0;
  ASSERT_TRUE(FSFileSize("yax86/vm/HDTEST/hd1.img", &size));
  EXPECT_EQ(size, HardDiskGeometryBlankSizeForMB(2));
}

}  // namespace
