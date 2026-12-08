#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "ff.h"
#include "shared/fs/fatfs_test_disk.h"
#include "shared/fs/fs_fatfs.h"
#include "shared/ui/browser_screen_fatfs.h"
#include "shared/ui/screen.h"
#include "shared/ui/vm_manager_screen_fatfs.h"
#include "shared/vm/vm_config_fatfs.h"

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

class VMManagerFatFsTest : public ::testing::Test {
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

TEST_F(VMManagerFatFsTest, CreateConfigureRenameCloneAndDeleteFlow) {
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
      .read_vm_config = nullptr,
      .boot_default = ctx.boot_default,
      .save_boot_default = SaveBootDefault,
      .now_us = nullptr,
      .set_problem = RecordProblem,
      .draw_progress = RecordProgress,
      .logger = nullptr,
      .log_module = nullptr,
      .list_hint = "ListHint",
      .browser_hint = "BrowseHint",
      .form_hint = "FormHint",
      .form_name_hint = "FormNameHint",
      .rename_hint = "RenameHint",
      .clone_hint = "CloneHint",
  };

  ScreenStack stack = {};
  ASSERT_TRUE(ScreenStackShow(&stack, VMManagerScreenOpen(&cfg)));
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_manager");
  EXPECT_STREQ(ScreenStackHint(&stack), "ListHint");

  // Only row on a blank card is "New VM"; Enter opens vm_create.
  PressKey(&stack, kUIKeyEnter);
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_create");
  EXPECT_STREQ(ScreenStackHint(&stack), "FormNameHint");

  // Type name "dos", move to HD1 (Memory, Video, Speed, FD1, FD2, HD1) and
  // disable HD1 so creation is fast, then add a blank 360KB floppy in FD1.
  TypeText(&stack, "dos");
  PressKey(&stack, kUIKeyDown);  // Memory
  EXPECT_STREQ(ScreenStackHint(&stack), "FormHint");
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
  // Default selection is New disk image (10MB) (row 1); move up to Disabled.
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
  EXPECT_STREQ(ScreenStackHint(&stack), "CloneHint");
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
  EXPECT_STREQ(ScreenStackHint(&stack), "RenameHint");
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

}  // namespace
