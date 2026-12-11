#include "shared/fs/file_list.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "shared/fs/fatfs_test_disk.h"

namespace {

class FileListTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fatfs_test::FormatFreshFat16Disk();
    ASSERT_EQ(f_mount(&volume_, "", 1), FR_OK);
  }

  void TearDown() override { f_mount(nullptr, "", 0); }

  void WriteFileOfSize(const char* path, uint32_t size) {
    FIL file;
    ASSERT_EQ(f_open(&file, path, FA_WRITE | FA_CREATE_ALWAYS), FR_OK) << path;
    uint8_t buf[256] = {};
    uint32_t left = size;
    while (left > 0) {
      const UINT chunk = left < sizeof(buf) ? left : sizeof(buf);
      UINT written = 0;
      ASSERT_EQ(f_write(&file, buf, chunk, &written), FR_OK) << path;
      ASSERT_EQ(written, chunk) << path;
      left -= chunk;
    }
    ASSERT_EQ(f_close(&file), FR_OK) << path;
  }

  FATFS volume_{};
};

bool Accept512Or1024(uint32_t size, void*) {
  return size == 512 || size == 1024;
}

bool Accept512(uint32_t size, void*) { return size == 512; }

bool AcceptMultipleOf512Above512(uint32_t size, void*) {
  return size > 512 && size <= 2048 && (size % 512) == 0;
}

TEST_F(FileListTest, SortsParentFoldersAndMatchingImages) {
  ASSERT_EQ(f_mkdir("YAX86"), FR_OK);
  ASSERT_EQ(f_mkdir("YAX86/ZDIR"), FR_OK);
  ASSERT_EQ(f_mkdir("YAX86/ADIR"), FR_OK);

  WriteFileOfSize("YAX86/B.IMG", 512);
  WriteFileOfSize("YAX86/A.IMG", 1024);
  WriteFileOfSize("YAX86/OTHER.BIN", 777);

  FileList list;
  FileListRead(
      &list, "yax86", kFileListScanFirst, nullptr, Accept512Or1024, nullptr,
      true);

  EXPECT_TRUE(list.is_readable);
  EXPECT_STREQ(list.path, "yax86");
  EXPECT_EQ(list.window_start, 0u);
  EXPECT_EQ(list.num_folder_entries, 5u);
  ASSERT_EQ(list.num_entries, 5u);

  EXPECT_EQ(list.entries[0].kind, kFileListParent);
  EXPECT_STREQ(list.entries[0].name, "..");
  EXPECT_EQ(list.entries[1].kind, kFileListFolder);
  EXPECT_STREQ(list.entries[1].name, "ADIR");
  EXPECT_EQ(list.entries[2].kind, kFileListFolder);
  EXPECT_STREQ(list.entries[2].name, "ZDIR");
  EXPECT_EQ(list.entries[3].kind, kFileListImage);
  EXPECT_STREQ(list.entries[3].name, "A.IMG");
  EXPECT_EQ(list.entries[3].size, 1024u);
  EXPECT_EQ(list.entries[4].kind, kFileListImage);
  EXPECT_STREQ(list.entries[4].name, "B.IMG");
  EXPECT_EQ(list.entries[4].size, 512u);

  char entry_path[kFSMaxPath + 1];
  EXPECT_TRUE(FileListEntryPath(&list, &list.entries[0], entry_path));
  EXPECT_STREQ(entry_path, "");
  EXPECT_TRUE(FileListEntryPath(&list, &list.entries[3], entry_path));
  EXPECT_STREQ(entry_path, "yax86/A.IMG");
}

TEST_F(FileListTest, RangeFilterIncludesMatchingSizes) {
  ASSERT_EQ(f_mkdir("RANGE"), FR_OK);
  WriteFileOfSize("RANGE/SMALL.IMG", 512);
  WriteFileOfSize("RANGE/MID1.IMG", 1024);
  WriteFileOfSize("RANGE/MID2.IMG", 1536);
  WriteFileOfSize("RANGE/ODD.IMG", 1025);
  WriteFileOfSize("RANGE/BIG.IMG", 2560);

  FileList list;
  FileListRead(
      &list, "range", kFileListScanFirst, nullptr, AcceptMultipleOf512Above512,
      nullptr, true);
  EXPECT_TRUE(list.is_readable);
  EXPECT_EQ(list.num_folder_entries, 3u);
  ASSERT_EQ(list.num_entries, 3u);
  EXPECT_EQ(list.entries[0].kind, kFileListParent);
  EXPECT_STREQ(list.entries[1].name, "MID1.IMG");
  EXPECT_EQ(list.entries[1].size, 1024u);
  EXPECT_STREQ(list.entries[2].name, "MID2.IMG");
  EXPECT_EQ(list.entries[2].size, 1536u);
}

TEST_F(FileListTest, RootEmptyAndUnmountedStates) {
  ASSERT_EQ(f_mkdir("IMAGES"), FR_OK);
  ASSERT_EQ(f_mkdir("EMPTY"), FR_OK);

  FileList root_list;
  FileListRead(
      &root_list, "", kFileListScanFirst, nullptr, Accept512, nullptr, true);
  EXPECT_TRUE(root_list.is_readable);
  EXPECT_EQ(root_list.window_start, 0u);
  EXPECT_EQ(root_list.num_folder_entries, 2u);
  ASSERT_EQ(root_list.num_entries, 2u);
  EXPECT_EQ(root_list.entries[0].kind, kFileListFolder);
  EXPECT_STREQ(root_list.entries[0].name, "EMPTY");
  EXPECT_EQ(root_list.entries[1].kind, kFileListFolder);
  EXPECT_STREQ(root_list.entries[1].name, "IMAGES");

  FileList empty_list;
  FileListRead(
      &empty_list, "EMPTY", kFileListScanFirst, nullptr, Accept512, nullptr,
      true);
  EXPECT_TRUE(empty_list.is_readable);
  EXPECT_EQ(empty_list.num_folder_entries, 1u);
  ASSERT_EQ(empty_list.num_entries, 1u);
  EXPECT_EQ(empty_list.entries[0].kind, kFileListParent);

  FileList unmounted;
  FileListRead(
      &unmounted, "images", kFileListScanFirst, nullptr, Accept512, nullptr,
      false);
  EXPECT_FALSE(unmounted.is_readable);
  EXPECT_EQ(unmounted.num_folder_entries, 1u);
  ASSERT_EQ(unmounted.num_entries, 1u);
  EXPECT_EQ(unmounted.entries[0].kind, kFileListParent);

  FileList unmounted_root;
  FileListRead(
      &unmounted_root, "", kFileListScanFirst, nullptr, Accept512, nullptr,
      false);
  EXPECT_FALSE(unmounted_root.is_readable);
  EXPECT_EQ(unmounted_root.num_folder_entries, 0u);
  EXPECT_EQ(unmounted_root.num_entries, 0u);
}

TEST_F(FileListTest, WindowsLargeFolderAcrossAllScanModes) {
  ASSERT_EQ(f_mkdir("BIG"), FR_OK);
  // Create 20 folders and 245 images in scrambled order so every scan exercises
  // sorting, plus hidden/system/wrong-size entries that must be ignored.
  // Sorted layout (266 total):
  //   0        : ".."
  //   1..20    : "D00".."D19"
  //   21..265  : "F000.IMG".."F244.IMG"
  for (int i = 0; i < 20; ++i) {
    const int n = (i * 7 + 3) % 20;
    char path[32];
    std::snprintf(path, sizeof(path), "BIG/D%02d", n);
    ASSERT_EQ(f_mkdir(path), FR_OK) << path;
  }
  for (int i = 0; i < 245; ++i) {
    const int n = (i * 37 + 11) % 245;
    char path[32];
    std::snprintf(path, sizeof(path), "BIG/F%03d.IMG", n);
    WriteFileOfSize(path, 512);
  }
  ASSERT_EQ(f_mkdir("BIG/HIDDIR"), FR_OK);
  WriteFileOfSize("BIG/HID.IMG", 512);
  WriteFileOfSize("BIG/SYS.IMG", 512);
  WriteFileOfSize("BIG/BAD.BIN", 777);
  ASSERT_EQ(fatfs_test::SetFatEntryAttr("HIDDIR     ", AM_HID), 1);
  ASSERT_EQ(fatfs_test::SetFatEntryAttr("HID     IMG", AM_HID), 1);
  ASSERT_EQ(fatfs_test::SetFatEntryAttr("SYS     IMG", AM_SYS), 1);

  constexpr uint16_t kTotal = 1 + 20 + 245;

  // ScanFirst: entries 0..11 ("..", "D00".."D10").
  FileList list;
  FileListRead(
      &list, "BIG", kFileListScanFirst, nullptr, Accept512, nullptr, true);
  EXPECT_TRUE(list.is_readable);
  EXPECT_EQ(list.num_folder_entries, kTotal);
  EXPECT_EQ(list.window_start, 0u);
  ASSERT_EQ(list.num_entries, kFileListWindowSize);
  EXPECT_EQ(list.entries[0].kind, kFileListParent);
  EXPECT_STREQ(list.entries[1].name, "D00");
  EXPECT_STREQ(list.entries[11].name, "D10");

  // ScanAfter using list.path and list.entries[11] directly (aliasing safe):
  // crosses from folders ("D11".."D19") into images ("F000.IMG".."F002.IMG").
  const FileListAnchor after_d10 = {
      .kind = list.entries[11].kind,
      .name = list.entries[11].name,
  };
  FileListRead(
      &list, list.path, kFileListScanAfter, &after_d10, Accept512, nullptr,
      true);
  EXPECT_EQ(list.num_folder_entries, kTotal);
  EXPECT_EQ(list.window_start, 12u);
  ASSERT_EQ(list.num_entries, kFileListWindowSize);
  EXPECT_EQ(list.entries[0].kind, kFileListFolder);
  EXPECT_STREQ(list.entries[0].name, "D11");
  EXPECT_EQ(list.entries[8].kind, kFileListFolder);
  EXPECT_STREQ(list.entries[8].name, "D19");
  EXPECT_EQ(list.entries[9].kind, kFileListImage);
  EXPECT_STREQ(list.entries[9].name, "F000.IMG");
  EXPECT_STREQ(list.entries[11].name, "F002.IMG");

  // ScanLast: entries 254..265 ("F233.IMG".."F244.IMG").
  FileListRead(
      &list, "BIG", kFileListScanLast, nullptr, Accept512, nullptr, true);
  EXPECT_EQ(list.num_folder_entries, kTotal);
  EXPECT_EQ(list.window_start, kTotal - kFileListWindowSize);
  ASSERT_EQ(list.num_entries, kFileListWindowSize);
  EXPECT_STREQ(list.entries[0].name, "F233.IMG");
  EXPECT_STREQ(list.entries[11].name, "F244.IMG");

  // ScanAfter near and at the very end returns partial or empty window.
  const FileListAnchor after_f240 = {
      .kind = kFileListImage,
      .name = "f240.img",
  };
  FileListRead(
      &list, "BIG", kFileListScanAfter, &after_f240, Accept512, nullptr, true);
  EXPECT_EQ(list.num_folder_entries, kTotal);
  EXPECT_EQ(list.window_start, 262u);
  ASSERT_EQ(list.num_entries, 4u);
  EXPECT_STREQ(list.entries[0].name, "F241.IMG");
  EXPECT_STREQ(list.entries[3].name, "F244.IMG");

  const FileListAnchor after_last = {
      .kind = kFileListImage,
      .name = "F244.IMG",
  };
  FileListRead(
      &list, "BIG", kFileListScanAfter, &after_last, Accept512, nullptr, true);
  EXPECT_EQ(list.num_folder_entries, kTotal);
  EXPECT_EQ(list.window_start, kTotal);
  EXPECT_EQ(list.num_entries, 0u);

  // ScanBefore with lowercase anchor (case-insensitive): entries 19..30.
  const FileListAnchor before_f010 = {
      .kind = kFileListImage,
      .name = "f010.img",
  };
  FileListRead(
      &list, "BIG", kFileListScanBefore, &before_f010, Accept512, nullptr,
      true);
  EXPECT_EQ(list.num_folder_entries, kTotal);
  EXPECT_EQ(list.window_start, 19u);
  ASSERT_EQ(list.num_entries, kFileListWindowSize);
  EXPECT_EQ(list.entries[0].kind, kFileListFolder);
  EXPECT_STREQ(list.entries[0].name, "D18");
  EXPECT_EQ(list.entries[1].kind, kFileListFolder);
  EXPECT_STREQ(list.entries[1].name, "D19");
  EXPECT_EQ(list.entries[2].kind, kFileListImage);
  EXPECT_STREQ(list.entries[2].name, "F000.IMG");
  EXPECT_STREQ(list.entries[11].name, "F009.IMG");

  // ScanBefore near start returns fewer than a full window starting at 0.
  const FileListAnchor before_d03 = {.kind = kFileListFolder, .name = "d03"};
  FileListRead(
      &list, "BIG", kFileListScanBefore, &before_d03, Accept512, nullptr, true);
  EXPECT_EQ(list.num_folder_entries, kTotal);
  EXPECT_EQ(list.window_start, 0u);
  ASSERT_EQ(list.num_entries, 4u);
  EXPECT_EQ(list.entries[0].kind, kFileListParent);
  EXPECT_STREQ(list.entries[3].name, "D02");

  // ScanFrom finds an existing entry (case-insensitive) and counts
  // predecessors.
  const FileListAnchor from_f150 = {
      .kind = kFileListImage,
      .name = "f150.img",
  };
  FileListRead(
      &list, "BIG", kFileListScanFrom, &from_f150, Accept512, nullptr, true);
  EXPECT_EQ(list.num_folder_entries, kTotal);
  EXPECT_EQ(list.window_start, 171u);
  ASSERT_EQ(list.num_entries, kFileListWindowSize);
  EXPECT_STREQ(list.entries[0].name, "F150.IMG");
  EXPECT_STREQ(list.entries[11].name, "F161.IMG");

  // ScanFrom with a missing name returns entries starting at the successor.
  const FileListAnchor from_missing = {
      .kind = kFileListImage,
      .name = "F150A.IMG",
  };
  FileListRead(
      &list, "BIG", kFileListScanFrom, &from_missing, Accept512, nullptr, true);
  EXPECT_EQ(list.num_folder_entries, kTotal);
  EXPECT_EQ(list.window_start, 172u);
  ASSERT_EQ(list.num_entries, kFileListWindowSize);
  EXPECT_STREQ(list.entries[0].name, "F151.IMG");
}

}  // namespace
