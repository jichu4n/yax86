#include "shared/ui/file_browser.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "core/fdc.h"
#include "core/hdc.h"
#include "shared/fs/fatfs_test_disk.h"
#include "shared/ui/browser_screen.h"
#include "shared/ui/floppy_drive_screen.h"
#include "shared/ui/list_box.h"
#include "shared/ui/ui_hints.h"

namespace {

std::string RowText(const BoxTextRow& row, uint8_t columns) {
  return std::string(reinterpret_cast<const char*>(row.chars), columns);
}

bool AlwaysUnmounted(void) { return false; }

class FileBrowserTest : public ::testing::Test {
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

TEST_F(FileBrowserTest, NavigatesFoldersSelectsCurrentAndMarksDrives) {
  ASSERT_EQ(f_mkdir("YAX86"), FR_OK);
  ASSERT_EQ(f_mkdir("YAX86/DISKS"), FR_OK);
  CreateZeroFile("YAX86/DISKS/DISK1.IMG", YFDCFormatImageSizes[0]);
  CreateZeroFile("YAX86/DISKS/DISK2.IMG", YFDCFormatImageSizes[0]);

  FileBrowser browser = {};
  browser.images = kFileBrowserFloppies;
  browser.current = "yax86/disks/disk2.img";
  browser.in_drives[kFloppyDriveA] = "yax86/disks/disk1.img";
  browser.in_drives[kFloppyDriveB] = "yax86/disks/disk2.img";

  uint16_t selected = FileBrowserOpen(&browser, "yax86/disks");
  EXPECT_FALSE(FileBrowserIsAtRoot(&browser));
  ASSERT_EQ(FileBrowserNumEntries(&browser), 3u);
  // 0: "..", 1: "DISK1.IMG", 2: "DISK2.IMG" (matches current).
  EXPECT_EQ(selected, 2u);
  EXPECT_EQ(browser.list.window_start, 0u);

  Box box = {};
  FileBrowserDraw(&browser, &box, selected);
  EXPECT_NE(
      RowText(box.text[0], box.columns).find("/yax86/disks"),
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

TEST_F(FileBrowserTest, EitherModeLabelsFloppyAndHardDisk) {
  ASSERT_EQ(f_mkdir("ALL"), FR_OK);
  CreateZeroFile("ALL/FLOP.IMG", YFDCFormatImageSizes[0]);
  CreateZeroFile("ALL/HARD10.IMG", Y_HDC_GEOMETRY_10MB_IMAGE_SIZE);
  CreateZeroFile("ALL/HARD2.IMG", 2u * 1024u * 1024u);
  CreateZeroFile("ALL/ODD.IMG", 2u * 1024u * 1024u + 1u);

  FileBrowser browser = {};
  browser.images = kFileBrowserEither;
  const uint16_t selected = FileBrowserOpen(&browser, "all");
  ASSERT_EQ(FileBrowserNumEntries(&browser), 4u);

  Box box = {};
  FileBrowserDraw(&browser, &box, selected);
  EXPECT_NE(
      RowText(box.text[2], box.columns).find("floppy"), std::string::npos);
  EXPECT_NE(
      RowText(box.text[3], box.columns).find("hard disk"), std::string::npos);
  EXPECT_NE(
      RowText(box.text[4], box.columns).find("hard disk"), std::string::npos);

  // Hard disk mode lists any valid hard disk size and excludes floppies and
  // non-sector-aligned files.
  browser.images = kFileBrowserHardDisks;
  FileBrowserOpen(&browser, "all");
  ASSERT_EQ(FileBrowserNumEntries(&browser), 3u);
  EXPECT_STREQ(browser.list.entries[1].name, "HARD10.IMG");
  EXPECT_STREQ(browser.list.entries[2].name, "HARD2.IMG");
}

TEST_F(FileBrowserTest, UnmountedAndEmptyFoldersRenderMessages) {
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

TEST_F(FileBrowserTest, BrowserScreenNavigatesSelectsAndReopens) {
  ASSERT_EQ(f_mkdir("DISKS"), FR_OK);
  CreateZeroFile("DISKS/A.IMG", YFDCFormatImageSizes[0]);

  FileBrowser browser = {};
  BrowserScreenSetStorage(&browser, nullptr);
  char chosen[kFSMaxPath + 1] = "stale";
  uint32_t size = 0;
  const BrowserScreenConfig config = {
      .images = kFileBrowserFloppies,
      .folder = "",
      .current = nullptr,
      .in_drives = nullptr,
      .path = chosen,
      .size = &size,
  };

  ScreenStack stack = {};
  ASSERT_TRUE(ScreenStackShow(&stack, BrowserScreenOpen(&config)));
  EXPECT_STREQ(chosen, "");
  EXPECT_STREQ(ScreenStackPageName(&stack), "browse");
  EXPECT_STREQ(ScreenStackHint(&stack), UIHintText(kUIHintBrowser));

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

struct FakeFloppyContext {
  DiskImage images[kNumFloppyDrives];
  int eject_count = 0;
  FloppyDrive last_ejected = kNumFloppyDrives;
  int insert_count = 0;
  FloppyDrive last_inserted_drive = kNumFloppyDrives;
  std::string last_inserted_path;
};

const DiskImage* FakeFloppyImage(void* context, FloppyDrive drive) {
  return &static_cast<FakeFloppyContext*>(context)->images[drive];
}

void FakeEjectFloppy(void* context, FloppyDrive drive) {
  auto* ctx = static_cast<FakeFloppyContext*>(context);
  ctx->images[drive].status = kDiskImageEjected;
  ctx->images[drive].path = nullptr;
  ++ctx->eject_count;
  ctx->last_ejected = drive;
}

void FakeInsertFloppy(void* context, FloppyDrive drive, const char* path) {
  auto* ctx = static_cast<FakeFloppyContext*>(context);
  ++ctx->insert_count;
  ctx->last_inserted_drive = drive;
  ctx->last_inserted_path = path;
}

TEST_F(FileBrowserTest, FloppyDriveScreenHandlesBuiltInEjectAndBrowseInsert) {
  ASSERT_EQ(f_mkdir("YAX86"), FR_OK);
  CreateZeroFile("YAX86/DOS.IMG", YFDCFormatImageSizes[0]);

  FileBrowser browser = {};
  BrowserScreenSetStorage(&browser, nullptr);
  FakeFloppyContext ctx = {};
  // Built-in floppy in FD1 (non-ejected, non-open), empty FD2.
  ctx.images[kFloppyDriveA].status = kDiskImageNotFound;
  ctx.images[kFloppyDriveB].status = kDiskImageEjected;

  const FloppyDriveScreenConfig config = {
      .context = &ctx,
      .floppy_image = FakeFloppyImage,
      .insert_floppy = FakeInsertFloppy,
      .eject_floppy = FakeEjectFloppy,
  };

  ScreenStack stack = {};
  ASSERT_TRUE(
      ScreenStackShow(&stack, FloppyDriveScreenOpen(&config, kFloppyDriveA)));
  EXPECT_STREQ(ScreenStackPageName(&stack), "fd1");
  EXPECT_STREQ(ScreenStackHint(&stack), UIHintText(kUIHintList));

  Box box = {};
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  EXPECT_NE(
      RowText(box.text[2], box.columns).find("built-in floppy"),
      std::string::npos);
  EXPECT_NE(
      RowText(box.text[6], box.columns).find("Swap disk image"),
      std::string::npos);
  EXPECT_NE(RowText(box.text[7], box.columns).find("Eject"), std::string::npos);

  // Select Eject -> stays on drive page, marks drive empty, removes Eject.
  ASSERT_TRUE(ScreenStackHandleKey(&stack, UIKeyEvent{kUIKeyDown, true}));
  ASSERT_TRUE(ScreenStackHandleKey(&stack, UIKeyEvent{kUIKeyEnter, true}));
  EXPECT_TRUE(ScreenStackIsOpen(&stack));
  EXPECT_EQ(ctx.eject_count, 1);
  EXPECT_EQ(ctx.last_ejected, kFloppyDriveA);
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  EXPECT_NE(RowText(box.text[2], box.columns).find("empty"), std::string::npos);
  EXPECT_NE(
      RowText(box.text[6], box.columns).find("Choose disk image"),
      std::string::npos);

  // Select Choose disk image -> opens browser in yax86.
  ASSERT_TRUE(ScreenStackHandleKey(&stack, UIKeyEvent{kUIKeyEnter, true}));
  EXPECT_STREQ(ScreenStackPageName(&stack), "browse");
  EXPECT_STREQ(ScreenStackHint(&stack), UIHintText(kUIHintBrowser));
  EXPECT_STREQ(browser.list.path, "yax86");

  // Move past ".." to DOS.IMG and select -> calls insert_floppy and closes.
  ASSERT_TRUE(ScreenStackHandleKey(&stack, UIKeyEvent{kUIKeyDown, true}));
  ASSERT_TRUE(ScreenStackHandleKey(&stack, UIKeyEvent{kUIKeyEnter, true}));
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
  EXPECT_EQ(ctx.insert_count, 1);
  EXPECT_EQ(ctx.last_inserted_drive, kFloppyDriveA);
  EXPECT_EQ(ctx.last_inserted_path, "yax86/DOS.IMG");
}

TEST_F(FileBrowserTest, WindowedNavigationAcross200Entries) {
  // 180 folders + 20 360KB floppy images + hidden/system/non-image entries.
  // Sorted visible layout in "BIG" (201 total):
  //   0        : ".."
  //   1..180   : "D000".."D179"
  //   181..200 : "IMG00.IMG".."IMG19.IMG"
  ASSERT_EQ(f_mkdir("BIG"), FR_OK);
  for (int i = 0; i < 180; ++i) {
    const int n = (i * 29 + 7) % 180;
    char path[32];
    std::snprintf(path, sizeof(path), "BIG/D%03d", n);
    ASSERT_EQ(f_mkdir(path), FR_OK) << path;
  }
  for (int i = 0; i < 20; ++i) {
    const int n = (i * 7 + 3) % 20;
    char path[32];
    std::snprintf(path, sizeof(path), "BIG/IMG%02d.IMG", n);
    CreateZeroFile(path, YFDCFormatImageSizes[0]);
  }
  ASSERT_EQ(f_mkdir("BIG/HIDDIR"), FR_OK);
  CreateZeroFile("BIG/HID.IMG", YFDCFormatImageSizes[0]);
  CreateZeroFile("BIG/SYS.IMG", YFDCFormatImageSizes[0]);
  CreateZeroFile("BIG/NOTES.TXT", 100);
  ASSERT_EQ(fatfs_test::SetFatEntryAttr("HIDDIR     ", AM_HID), 1);
  ASSERT_EQ(fatfs_test::SetFatEntryAttr("HID     IMG", AM_HID), 1);
  ASSERT_EQ(fatfs_test::SetFatEntryAttr("SYS     IMG", AM_SYS), 1);

  constexpr uint16_t kTotal = 201;
  FileBrowser browser = {};
  browser.images = kFileBrowserFloppies;
  uint16_t selected = FileBrowserOpen(&browser, "BIG");
  ASSERT_EQ(FileBrowserNumEntries(&browser), kTotal);
  EXPECT_EQ(selected, 0u);
  EXPECT_EQ(browser.list.window_start, 0u);
  ASSERT_EQ(browser.list.num_entries, kListBoxRows);

  // Scroll arrows at top: no up arrow, down arrow present, no truncation note.
  Box box = {};
  FileBrowserDraw(&browser, &box, selected);
  EXPECT_NE(box.text[1].chars[box.columns - 1], kBoxArrowUp);
  EXPECT_EQ(box.text[kListBoxRows].chars[box.columns - 1], kBoxArrowDown);
  EXPECT_EQ(
      RowText(box.text[kListBoxRows + 1], box.columns).find("64"),
      std::string::npos);

  auto MoveKey = [&](UIKey key) {
    ASSERT_TRUE(ListBoxMove(key, FileBrowserNumEntries(&browser), &selected));
    FileBrowserScrollTo(&browser, &selected);
  };

  // Move Down across the bottom window edge (0 -> 11 stays in window, 12
  // slides window to 1..12, 13 slides to 2..13).
  for (int i = 0; i < kListBoxRows - 1; ++i) {
    MoveKey(kUIKeyDown);
  }
  EXPECT_EQ(selected, 11u);
  EXPECT_EQ(browser.list.window_start, 0u);
  EXPECT_STREQ(browser.list.entries[11].name, "D010");

  MoveKey(kUIKeyDown);
  EXPECT_EQ(selected, 12u);
  EXPECT_EQ(browser.list.window_start, 1u);
  EXPECT_STREQ(browser.list.entries[0].name, "D000");
  EXPECT_STREQ(browser.list.entries[11].name, "D011");

  MoveKey(kUIKeyDown);
  EXPECT_EQ(selected, 13u);
  EXPECT_EQ(browser.list.window_start, 2u);
  EXPECT_STREQ(browser.list.entries[11].name, "D012");

  // Both scroll arrows show in the middle.
  FileBrowserDraw(&browser, &box, selected);
  EXPECT_EQ(box.text[1].chars[box.columns - 1], kBoxArrowUp);
  EXPECT_EQ(box.text[kListBoxRows].chars[box.columns - 1], kBoxArrowDown);
  EXPECT_EQ(box.text[kListBoxRows].attrs[2], kBoxAttrSelected);

  // Move Up across the top window edge back to 1 and 0.
  for (int i = 0; i < kListBoxRows - 1; ++i) {
    MoveKey(kUIKeyUp);
  }
  EXPECT_EQ(selected, 2u);
  EXPECT_EQ(browser.list.window_start, 2u);

  MoveKey(kUIKeyUp);
  EXPECT_EQ(selected, 1u);
  EXPECT_EQ(browser.list.window_start, 1u);
  EXPECT_STREQ(browser.list.entries[0].name, "D000");

  MoveKey(kUIKeyUp);
  EXPECT_EQ(selected, 0u);
  EXPECT_EQ(browser.list.window_start, 0u);
  EXPECT_EQ(browser.list.entries[0].kind, kFileListParent);

  // Wrap Up from 0 to last (200 = IMG19.IMG), then Down back to 0 ("..").
  MoveKey(kUIKeyUp);
  EXPECT_EQ(selected, kTotal - 1);
  EXPECT_EQ(browser.list.window_start, kTotal - kListBoxRows);
  EXPECT_STREQ(browser.list.entries[kListBoxRows - 1].name, "IMG19.IMG");
  FileBrowserDraw(&browser, &box, selected);
  EXPECT_EQ(box.text[1].chars[box.columns - 1], kBoxArrowUp);
  EXPECT_NE(box.text[kListBoxRows].chars[box.columns - 1], kBoxArrowDown);

  MoveKey(kUIKeyDown);
  EXPECT_EQ(selected, 0u);
  EXPECT_EQ(browser.list.window_start, 0u);
  EXPECT_EQ(browser.list.entries[0].kind, kFileListParent);

  // PageUp at the top stops at 0.
  MoveKey(kUIKeyPageUp);
  EXPECT_EQ(selected, 0u);
  EXPECT_EQ(browser.list.window_start, 0u);

  // PageDown from 0 all the way to the end, checking mid-list positions and
  // clamping at the bottom end.
  MoveKey(kUIKeyPageDown);
  EXPECT_EQ(selected, 12u);
  EXPECT_EQ(browser.list.window_start, 1u);
  EXPECT_STREQ(browser.list.entries[11].name, "D011");

  MoveKey(kUIKeyPageDown);
  EXPECT_EQ(selected, 24u);
  EXPECT_EQ(browser.list.window_start, 13u);
  EXPECT_STREQ(browser.list.entries[11].name, "D023");

  while (selected < kTotal - 1) {
    MoveKey(kUIKeyPageDown);
  }
  EXPECT_EQ(selected, kTotal - 1);
  EXPECT_EQ(browser.list.window_start, kTotal - kListBoxRows);
  EXPECT_STREQ(browser.list.entries[kListBoxRows - 1].name, "IMG19.IMG");

  // PageDown at the bottom stays at the bottom.
  MoveKey(kUIKeyPageDown);
  EXPECT_EQ(selected, kTotal - 1);
  EXPECT_EQ(browser.list.window_start, kTotal - kListBoxRows);

  // PageUp from the bottom back to the middle and all the way to 0.
  MoveKey(kUIKeyPageUp);
  EXPECT_EQ(selected, kTotal - 1 - kListBoxRows);
  EXPECT_EQ(browser.list.window_start, selected);
  EXPECT_STREQ(browser.list.entries[0].name, "IMG07.IMG");

  MoveKey(kUIKeyPageUp);
  EXPECT_EQ(selected, kTotal - 1 - 2 * kListBoxRows);
  EXPECT_EQ(browser.list.window_start, selected);
  EXPECT_STREQ(browser.list.entries[0].name, "D175");

  while (selected > 0) {
    MoveKey(kUIKeyPageUp);
  }
  EXPECT_EQ(selected, 0u);
  EXPECT_EQ(browser.list.window_start, 0u);

  // Open with current image far down the list (middle and near end).
  browser.current = "big/img05.img";
  selected = FileBrowserOpen(&browser, "BIG");
  EXPECT_EQ(selected, 186u);
  EXPECT_GE(selected, browser.list.window_start);
  EXPECT_LT(selected, browser.list.window_start + browser.list.num_entries);
  EXPECT_EQ(browser.list.num_entries, kListBoxRows);
  EXPECT_STREQ(
      browser.list.entries[selected - browser.list.window_start].name,
      "IMG05.IMG");

  browser.current = "big/img18.img";
  selected = FileBrowserOpen(&browser, "BIG");
  EXPECT_EQ(selected, 199u);
  EXPECT_EQ(browser.list.window_start, kTotal - kListBoxRows);
  EXPECT_EQ(browser.list.num_entries, kListBoxRows);
  EXPECT_STREQ(
      browser.list.entries[selected - browser.list.window_start].name,
      "IMG18.IMG");

  // Selecting IMG18.IMG returns its full path and size.
  char chosen[kFSMaxPath + 1] = {};
  uint32_t size = 0;
  EXPECT_EQ(
      FileBrowserSelect(&browser, &selected, chosen, &size),
      kFileBrowserSelectedImage);
  EXPECT_STREQ(chosen, "BIG/IMG18.IMG");
  EXPECT_EQ(size, YFDCFormatImageSizes[0]);

  // Missing current falls back to 0 at window start 0.
  browser.current = "big/missing.img";
  selected = FileBrowserOpen(&browser, "BIG");
  EXPECT_EQ(selected, 0u);
  EXPECT_EQ(browser.list.window_start, 0u);

  // Enter folder D120 far down the list, then go up -> D120 is selected.
  browser.current = nullptr;
  selected = FileBrowserOpen(&browser, "BIG/D120");
  EXPECT_EQ(selected, 0u);
  selected = FileBrowserUp(&browser);
  EXPECT_STREQ(browser.list.path, "BIG");
  EXPECT_EQ(selected, 121u);
  EXPECT_EQ(browser.list.num_entries, kListBoxRows);
  EXPECT_STREQ(
      browser.list.entries[selected - browser.list.window_start].name, "D120");

  // Enter folder D003 near the top, then go up -> window starts at 0.
  FileBrowserOpen(&browser, "BIG/D003");
  selected = FileBrowserUp(&browser);
  EXPECT_EQ(selected, 4u);
  EXPECT_EQ(browser.list.window_start, 0u);
  EXPECT_STREQ(browser.list.entries[4].name, "D003");
}

TEST_F(FileBrowserTest, HandlesFolderChangesBetweenScansAndOver255Entries) {
  // 265 folders + 5 floppy images = 271 entries (> 255, exercises uint16_t).
  ASSERT_EQ(f_mkdir("HUGE"), FR_OK);
  for (int i = 0; i < 265; ++i) {
    char path[32];
    std::snprintf(path, sizeof(path), "HUGE/D%03d", i);
    ASSERT_EQ(f_mkdir(path), FR_OK) << path;
  }
  for (int i = 0; i < 5; ++i) {
    char path[32];
    std::snprintf(path, sizeof(path), "HUGE/F%02d.IMG", i);
    CreateZeroFile(path, YFDCFormatImageSizes[0]);
  }

  FileBrowser browser = {};
  BrowserScreenSetStorage(&browser, nullptr);
  char chosen[kFSMaxPath + 1] = {};
  uint32_t size = 0;
  const BrowserScreenConfig config = {
      .images = kFileBrowserFloppies,
      .folder = "HUGE",
      .current = nullptr,
      .in_drives = nullptr,
      .path = chosen,
      .size = &size,
  };

  ScreenStack stack = {};
  ASSERT_TRUE(ScreenStackShow(&stack, BrowserScreenOpen(&config)));
  ASSERT_EQ(FileBrowserNumEntries(&browser), 271u);

  // Wrap from 0 up to 270 (F04.IMG, index > 255) and select it through
  // BrowserScreen.
  ASSERT_TRUE(ScreenStackHandleKey(&stack, UIKeyEvent{kUIKeyUp, true}));
  EXPECT_EQ(browser.list.window_start, 259u);
  ASSERT_TRUE(ScreenStackHandleKey(&stack, UIKeyEvent{kUIKeyEnter, true}));
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
  EXPECT_STREQ(chosen, "HUGE/F04.IMG");
  EXPECT_EQ(size, YFDCFormatImageSizes[0]);

  // Direct folder mutation between scans: position window at D050..D061,
  // add an entry before the window, and delete the window's anchor entry.
  uint16_t selected = FileBrowserOpen(&browser, "HUGE/D050");
  selected = FileBrowserUp(&browser);
  ASSERT_EQ(selected, 51u);
  ASSERT_EQ(browser.list.window_start, 51u);
  ASSERT_STREQ(browser.list.entries[0].name, "D050");

  // Add A000 (sorts before D050) and delete D050 (the window's first entry),
  // leaving the total at 271 while shifting D051..D061.
  ASSERT_EQ(f_mkdir("HUGE/A000"), FR_OK);
  ASSERT_EQ(f_unlink("HUGE/D050"), FR_OK);

  // Move Down across the bottom edge -> triggers ScanAfter("D050"), keeps
  // selection valid inside the rescanned window and picks up D062.
  selected = (uint16_t)(browser.list.window_start + kListBoxRows);
  FileBrowserScrollTo(&browser, &selected);
  EXPECT_EQ(FileBrowserNumEntries(&browser), 271u);
  EXPECT_GE(selected, browser.list.window_start);
  EXPECT_LT(selected, browser.list.window_start + browser.list.num_entries);
  EXPECT_STREQ(
      browser.list.entries[selected - browser.list.window_start].name, "D062");

  // Now add two more entries before the window and scroll Up across the top
  // edge -> total grows to 273 and selection stays inside the rescanned window.
  ASSERT_EQ(f_mkdir("HUGE/A001"), FR_OK);
  ASSERT_EQ(f_mkdir("HUGE/A002"), FR_OK);
  selected = (uint16_t)(browser.list.window_start - 1);
  FileBrowserScrollTo(&browser, &selected);
  EXPECT_EQ(FileBrowserNumEntries(&browser), 273u);
  EXPECT_GE(selected, browser.list.window_start);
  EXPECT_LT(selected, browser.list.window_start + browser.list.num_entries);

  // Delete the trailing images while positioned near the end, then scroll Down
  // past the shrunken end -> falls back to ScanLast and clamps selection.
  selected = FileBrowserOpen(&browser, "HUGE");
  ASSERT_TRUE(
      ListBoxMove(kUIKeyUp, FileBrowserNumEntries(&browser), &selected));
  FileBrowserScrollTo(&browser, &selected);
  ASSERT_EQ(selected, 272u);
  ASSERT_EQ(f_unlink("HUGE/F04.IMG"), FR_OK);
  ASSERT_EQ(f_unlink("HUGE/F03.IMG"), FR_OK);
  ASSERT_EQ(f_unlink("HUGE/F02.IMG"), FR_OK);
  // Move back to top and wrap to end with stale total -> clamps to new last.
  selected = 0;
  FileBrowserScrollTo(&browser, &selected);
  ASSERT_EQ(FileBrowserNumEntries(&browser), 270u);
  // Remove two more before wrapping to end.
  ASSERT_EQ(f_unlink("HUGE/F01.IMG"), FR_OK);
  ASSERT_EQ(f_unlink("HUGE/F00.IMG"), FR_OK);
  selected = 269;
  FileBrowserScrollTo(&browser, &selected);
  EXPECT_EQ(FileBrowserNumEntries(&browser), 268u);
  EXPECT_EQ(selected, 267u);
  EXPECT_STREQ(
      browser.list.entries[selected - browser.list.window_start].name, "D264");
}

TEST_F(FileBrowserTest, LongFilenamesDisplaySelectAndRefreshWhenStale) {
  ASSERT_EQ(f_mkdir("Games"), FR_OK);
  const std::string disk1 =
      "Prince of Persia (1990)(Broderbund Software)(Disk 1 of 2).img";
  const std::string disk2 =
      "Prince of Persia (1990)(Broderbund Software)(Disk 2 of 2).img";
  const std::string short_name = "Zelda.img";
  CreateZeroFile(("Games/" + disk1).c_str(), YFDCFormatImageSizes[0]);
  CreateZeroFile(("Games/" + disk2).c_str(), YFDCFormatImageSizes[0]);
  CreateZeroFile(("Games/" + short_name).c_str(), YFDCFormatImageSizes[0]);

  const std::string disk1_path = "Games/" + disk1;
  const std::string disk2_path = "Games/" + disk2;
  FileBrowser browser = {};
  browser.images = kFileBrowserFloppies;
  browser.current = disk2_path.c_str();
  browser.in_drives[kFloppyDriveA] = disk1_path.c_str();
  browser.in_drives[kFloppyDriveB] = disk2_path.c_str();

  uint16_t selected = FileBrowserOpen(&browser, "Games");
  ASSERT_EQ(FileBrowserNumEntries(&browser), 4u);
  // 0: "..", 1: Disk 1 of 2, 2: Disk 2 of 2 (current), 3: Zelda.img.
  EXPECT_EQ(selected, 2u);

  // Title preserves case; long names are shortened with '~' keeping their ends,
  // and both in FD1 / in FD2 notes appear on the right.
  Box box = {};
  FileBrowserDraw(&browser, &box, selected);
  EXPECT_NE(
      RowText(box.text[0], box.columns).find("/Games"), std::string::npos);
  const std::string row1 = RowText(box.text[2], box.columns);
  const std::string row2 = RowText(box.text[3], box.columns);
  const std::string row3 = RowText(box.text[4], box.columns);
  EXPECT_NE(row1.find("Prince of Per~k 1 of 2).img in FD1"), std::string::npos);
  EXPECT_NE(row2.find("Prince of Per~k 2 of 2).img in FD2"), std::string::npos);
  EXPECT_NE(row3.find("Zelda.img"), std::string::npos);

  // Selecting Disk 2 recovers its full path via dir_index resolution.
  char chosen[kFSMaxPath + 1] = {};
  uint32_t size = 0;
  EXPECT_EQ(
      FileBrowserSelect(&browser, &selected, chosen, &size),
      kFileBrowserSelectedImage);
  EXPECT_STREQ(chosen, disk2_path.c_str());
  EXPECT_EQ(size, YFDCFormatImageSizes[0]);

  // Mutate the folder under the window: remove Disk 2 and create a different
  // file that reuses its directory slot, then try selecting the stale entry ->
  // must NOT return the new file; must refresh the window instead.
  ASSERT_EQ(f_unlink(disk2_path.c_str()), FR_OK);
  CreateZeroFile("Games/Replacement.img", YFDCFormatImageSizes[0]);
  chosen[0] = '\0';
  EXPECT_EQ(
      FileBrowserSelect(&browser, &selected, chosen, &size),
      kFileBrowserRefreshed);
  EXPECT_STREQ(chosen, "");
  EXPECT_EQ(FileBrowserNumEntries(&browser), 4u);
  EXPECT_EQ(selected, 2u);
  EXPECT_STREQ(browser.list.entries[2].name, "Replacement.img");
}

TEST_F(FileBrowserTest, OpensTargetBeyondFirstWindowOfIdenticalSortKeys) {
  ASSERT_EQ(f_mkdir("TIES"), FR_OK);
  // 16 images sharing the exact same first 64 characters (exceeding one
  // 12-entry window) so OpenFolderWithTarget() must take its exact dir_index
  // fallback for entries past the first 12.
  const std::string shared_prefix(kFileListSortKeyLength, 'A');
  std::vector<std::string> paths;
  for (int i = 0; i < 16; ++i) {
    char suffix[16];
    std::snprintf(suffix, sizeof(suffix), "_%02d.img", i);
    const std::string path = "TIES/" + shared_prefix + suffix;
    CreateZeroFile(path.c_str(), YFDCFormatImageSizes[0]);
    paths.push_back(path);
  }

  // Target the 14th image (index 14 including "..") — past the first 12-entry
  // window, with more entries still following it.
  FileBrowser browser = {};
  browser.images = kFileBrowserFloppies;
  browser.current = paths[13].c_str();
  uint16_t selected = FileBrowserOpen(&browser, "TIES");
  ASSERT_EQ(FileBrowserNumEntries(&browser), 17u);
  EXPECT_EQ(selected, 14u);
  EXPECT_EQ(browser.list.num_entries, kListBoxRows);
  char chosen[kFSMaxPath + 1] = {};
  uint32_t size = 0;
  EXPECT_EQ(
      FileBrowserSelect(&browser, &selected, chosen, &size),
      kFileBrowserSelectedImage);
  EXPECT_STREQ(chosen, paths[13].c_str());

  // Target the very last image (index 16 including "..") — exercises the exact
  // dir_index fallback followed by ScanLast to keep the bottom window full.
  browser.current = paths[15].c_str();
  selected = FileBrowserOpen(&browser, "TIES");
  EXPECT_EQ(selected, 16u);
  EXPECT_EQ(browser.list.num_entries, kListBoxRows);
  EXPECT_EQ(browser.list.window_start, 17u - kListBoxRows);
  chosen[0] = '\0';
  EXPECT_EQ(
      FileBrowserSelect(&browser, &selected, chosen, &size),
      kFileBrowserSelectedImage);
  EXPECT_STREQ(chosen, paths[15].c_str());
}

}  // namespace
