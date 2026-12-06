#include "shared/ui/file_browser_fatfs.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <string>

#include "core/fdc.h"
#include "core/hdc.h"
#include "shared/fs/fatfs_test_disk.h"
#include "shared/ui/browser_screen_fatfs.h"
#include "shared/ui/list_box.h"

namespace {

std::string RowText(const BoxTextRow& row, uint8_t columns) {
  return std::string(reinterpret_cast<const char*>(row.chars), columns);
}

bool AlwaysUnmounted(void) { return false; }

class FileBrowserFatFsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fatfs_test::FormatFreshFat16Disk();
    ASSERT_EQ(f_mount(&volume_, "", 1), FR_OK);
  }

  void TearDown() override { f_mount(nullptr, "", 0); }

  void CreateZeroFile(const char* path, uint32_t size) {
    uint8_t scratch[512];
    FSTransfer transfer = {};
    transfer.buffer = scratch;
    transfer.buffer_size = sizeof(scratch);
    transfer.total = size;
    ASSERT_EQ(FSWriteZeros(path, size, &transfer), FR_OK);
  }

  FATFS volume_{};
};

TEST_F(FileBrowserFatFsTest, NavigatesFoldersSelectsCurrentAndMarksDrives) {
  ASSERT_EQ(f_mkdir("YAX86"), FR_OK);
  ASSERT_EQ(f_mkdir("YAX86/DISKS"), FR_OK);
  CreateZeroFile("YAX86/DISKS/DISK1.IMG", YFDCFormatImageSizes[0]);
  CreateZeroFile("YAX86/DISKS/DISK2.IMG", YFDCFormatImageSizes[0]);

  FileBrowser browser = {};
  browser.images = kFileBrowserFloppies;
  browser.current = "yax86/disks/disk2.img";
  browser.in_drives[kFloppyDriveA] = "yax86/disks/disk1.img";
  browser.in_drives[kFloppyDriveB] = "yax86/disks/disk2.img";

  uint8_t selected = FileBrowserOpen(&browser, "yax86/disks");
  EXPECT_FALSE(FileBrowserIsAtRoot(&browser));
  ASSERT_EQ(FileBrowserNumEntries(&browser), 3u);
  // 0: "..", 1: "DISK1.IMG", 2: "DISK2.IMG" (matches current).
  EXPECT_EQ(selected, 2u);

  Box box = {};
  FileBrowserDraw(&browser, &box, selected);
  EXPECT_NE(
      RowText(box.text[0], box.columns).find("/YAX86/DISKS"),
      std::string::npos);
  EXPECT_NE(RowText(box.text[1], box.columns).find("<DIR>"), std::string::npos);
  EXPECT_NE(
      RowText(box.text[2], box.columns).find("in FD1"), std::string::npos);
  EXPECT_NE(
      RowText(box.text[3], box.columns).find("in FD2"), std::string::npos);
  EXPECT_EQ(box.text[3].attrs[2], kBoxAttrSelected);

  // Select DISK2.IMG -> returns path and size.
  char chosen[kFSMaxPath + 1] = {};
  uint32_t size = 0;
  EXPECT_EQ(
      FileBrowserSelect(&browser, &selected, chosen, &size),
      kFileBrowserSelectedImage);
  EXPECT_STREQ(chosen, "yax86/disks/DISK2.IMG");
  EXPECT_EQ(size, YFDCFormatImageSizes[0]);

  // Select ".." -> goes up to YAX86 and highlights DISKS.
  selected = 0;
  EXPECT_EQ(
      FileBrowserSelect(&browser, &selected, chosen, &size),
      kFileBrowserOpenedFolder);
  EXPECT_STREQ(browser.list.path, "yax86");
  EXPECT_EQ(selected, 1u);
  EXPECT_STREQ(browser.list.entries[selected].name, "DISKS");

  // Go up to root.
  selected = FileBrowserUp(&browser);
  EXPECT_TRUE(FileBrowserIsAtRoot(&browser));
  EXPECT_EQ(selected, 0u);
  EXPECT_STREQ(browser.list.entries[0].name, "YAX86");
}

TEST_F(FileBrowserFatFsTest, EitherModeLabelsFloppyAndHardDisk) {
  ASSERT_EQ(f_mkdir("ALL"), FR_OK);
  CreateZeroFile("ALL/FLOP.IMG", YFDCFormatImageSizes[0]);
  CreateZeroFile("ALL/HARD.IMG", Y_HDC_GEOMETRY_10MB_IMAGE_SIZE);

  FileBrowser browser = {};
  browser.images = kFileBrowserEither;
  const uint8_t selected = FileBrowserOpen(&browser, "all");
  ASSERT_EQ(FileBrowserNumEntries(&browser), 3u);

  Box box = {};
  FileBrowserDraw(&browser, &box, selected);
  EXPECT_NE(
      RowText(box.text[2], box.columns).find("floppy"), std::string::npos);
  EXPECT_NE(
      RowText(box.text[3], box.columns).find("hard disk"), std::string::npos);
}

TEST_F(FileBrowserFatFsTest, UnmountedAndEmptyFoldersRenderMessages) {
  FileBrowser browser = {};
  browser.images = kFileBrowserFloppies;
  browser.ensure_mounted = AlwaysUnmounted;
  FileBrowserOpen(&browser, "");

  Box box = {};
  FileBrowserDraw(&browser, &box, 0);
  EXPECT_NE(
      RowText(box.text[1], box.columns).find("The card cannot be read"),
      std::string::npos);

  browser.ensure_mounted = nullptr;
  browser.images = kFileBrowserHardDisks;
  FileBrowserOpen(&browser, "");
  FileBrowserDraw(&browser, &box, 0);
  EXPECT_NE(
      RowText(box.text[2], box.columns).find("No folders or hard disk images"),
      std::string::npos);
}

TEST_F(FileBrowserFatFsTest, BrowserScreenNavigatesSelectsAndReopens) {
  ASSERT_EQ(f_mkdir("DISKS"), FR_OK);
  CreateZeroFile("DISKS/A.IMG", YFDCFormatImageSizes[0]);

  FileBrowser browser = {};
  char chosen[kFSMaxPath + 1] = "stale";
  uint32_t size = 0;
  const BrowserScreenConfig config = {
      .browser = &browser,
      .images = kFileBrowserFloppies,
      .folder = "",
      .current = nullptr,
      .in_drives = nullptr,
      .ensure_mounted = nullptr,
      .hint = nullptr,
      .path = chosen,
      .size = &size,
  };

  ScreenStack stack = {};
  ASSERT_TRUE(ScreenStackShow(&stack, BrowserScreenOpen(&config)));
  EXPECT_STREQ(chosen, "");
  EXPECT_STREQ(ScreenStackPageName(&stack), "browse");
  EXPECT_STREQ(ScreenStackHint(&stack), kBrowserScreenDefaultHint);

  // Enter opens the DISKS folder (staying on the browser screen).
  ASSERT_TRUE(ScreenStackHandleKey(&stack, UIKeyEvent{kUIKeyEnter, true}));
  EXPECT_TRUE(ScreenStackIsOpen(&stack));
  EXPECT_STREQ(browser.list.path, "DISKS");

  // Backspace goes up from DISKS to root instead of closing.
  ASSERT_TRUE(ScreenStackHandleKey(&stack, UIKeyEvent{kUIKeyBackspace, true}));
  EXPECT_TRUE(ScreenStackIsOpen(&stack));
  EXPECT_TRUE(FileBrowserIsAtRoot(&browser));

  // Re-enter DISKS, move past ".." to A.IMG, and select it -> closes screen.
  ASSERT_TRUE(ScreenStackHandleKey(&stack, UIKeyEvent{kUIKeyEnter, true}));
  ASSERT_TRUE(ScreenStackHandleKey(&stack, UIKeyEvent{kUIKeyDown, true}));
  ASSERT_TRUE(ScreenStackHandleKey(&stack, UIKeyEvent{kUIKeyEnter, true}));
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
  EXPECT_STREQ(chosen, "DISKS/A.IMG");
  EXPECT_EQ(size, YFDCFormatImageSizes[0]);

  // Reopen clears chosen and restores the folder where it was left.
  ASSERT_TRUE(ScreenStackShow(&stack, BrowserScreenReopen()));
  EXPECT_STREQ(chosen, "");
  EXPECT_STREQ(browser.list.path, "DISKS");
  // Esc closes directly even when not at root.
  ASSERT_TRUE(ScreenStackHandleKey(&stack, UIKeyEvent{kUIKeyEsc, true}));
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
}

}  // namespace
