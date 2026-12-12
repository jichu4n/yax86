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

void ReadList(
    FileList* list, const char* path, FileListScanMode mode,
    const FileListAnchor* anchor, FileListAcceptSize accept_size,
    bool is_mounted = true) {
  const FileListScanOptions options = {
      .mode = mode,
      .anchor = anchor,
      .accept_size = accept_size,
      .on_entry = nullptr,
      .context = nullptr,
      .is_volume_mounted = is_mounted,
  };
  FileListRead(list, path, &options);
}

TEST_F(FileListTest, SortsParentFoldersAndMatchingImages) {
  ASSERT_EQ(f_mkdir("YAX86"), FR_OK);
  ASSERT_EQ(f_mkdir("YAX86/ZDIR"), FR_OK);
  ASSERT_EQ(f_mkdir("YAX86/ADIR"), FR_OK);

  WriteFileOfSize("YAX86/B.IMG", 512);
  WriteFileOfSize("YAX86/A.IMG", 1024);
  WriteFileOfSize("YAX86/OTHER.BIN", 777);

  FileList list;
  ReadList(&list, "yax86", kFileListScanFirst, nullptr, Accept512Or1024);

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

  char full_name[kFSMaxName + 1];
  EXPECT_TRUE(FileListResolveEntryName(&list, &list.entries[0], full_name));
  EXPECT_STREQ(full_name, "..");
  EXPECT_TRUE(FileListResolveEntryName(&list, &list.entries[3], full_name));
  EXPECT_STREQ(full_name, "A.IMG");
}

TEST_F(FileListTest, RangeFilterIncludesMatchingSizes) {
  ASSERT_EQ(f_mkdir("RANGE"), FR_OK);
  WriteFileOfSize("RANGE/SMALL.IMG", 512);
  WriteFileOfSize("RANGE/MID1.IMG", 1024);
  WriteFileOfSize("RANGE/MID2.IMG", 1536);
  WriteFileOfSize("RANGE/ODD.IMG", 1025);
  WriteFileOfSize("RANGE/BIG.IMG", 2560);

  FileList list;
  ReadList(
      &list, "range", kFileListScanFirst, nullptr, AcceptMultipleOf512Above512);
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
  ReadList(&root_list, "", kFileListScanFirst, nullptr, Accept512);
  EXPECT_TRUE(root_list.is_readable);
  EXPECT_EQ(root_list.window_start, 0u);
  EXPECT_EQ(root_list.num_folder_entries, 2u);
  ASSERT_EQ(root_list.num_entries, 2u);
  EXPECT_EQ(root_list.entries[0].kind, kFileListFolder);
  EXPECT_STREQ(root_list.entries[0].name, "EMPTY");
  EXPECT_EQ(root_list.entries[1].kind, kFileListFolder);
  EXPECT_STREQ(root_list.entries[1].name, "IMAGES");

  FileList empty_list;
  ReadList(&empty_list, "EMPTY", kFileListScanFirst, nullptr, Accept512);
  EXPECT_TRUE(empty_list.is_readable);
  EXPECT_EQ(empty_list.num_folder_entries, 1u);
  ASSERT_EQ(empty_list.num_entries, 1u);
  EXPECT_EQ(empty_list.entries[0].kind, kFileListParent);

  FileList unmounted;
  ReadList(&unmounted, "images", kFileListScanFirst, nullptr, Accept512, false);
  EXPECT_FALSE(unmounted.is_readable);
  EXPECT_EQ(unmounted.num_folder_entries, 1u);
  ASSERT_EQ(unmounted.num_entries, 1u);
  EXPECT_EQ(unmounted.entries[0].kind, kFileListParent);

  FileList unmounted_root;
  ReadList(&unmounted_root, "", kFileListScanFirst, nullptr, Accept512, false);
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
  ReadList(&list, "BIG", kFileListScanFirst, nullptr, Accept512);
  EXPECT_TRUE(list.is_readable);
  EXPECT_EQ(list.num_folder_entries, kTotal);
  EXPECT_EQ(list.window_start, 0u);
  ASSERT_EQ(list.num_entries, kFileListWindowSize);
  EXPECT_EQ(list.entries[0].kind, kFileListParent);
  EXPECT_STREQ(list.entries[1].name, "D00");
  EXPECT_STREQ(list.entries[11].name, "D10");

  // ScanAfter using list.path and list.entries[11].sort_key directly (aliasing
  // safe): crosses from folders ("D11".."D19") into images
  // ("F000.IMG".."F002.IMG").
  const FileListAnchor after_d10 = {
      .kind = list.entries[11].kind,
      .name = list.entries[11].sort_key,
      .has_dir_index = true,
      .dir_index = list.entries[11].dir_index,
  };
  ReadList(&list, list.path, kFileListScanAfter, &after_d10, Accept512);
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
  ReadList(&list, "BIG", kFileListScanLast, nullptr, Accept512);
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
  ReadList(&list, "BIG", kFileListScanAfter, &after_f240, Accept512);
  EXPECT_EQ(list.num_folder_entries, kTotal);
  EXPECT_EQ(list.window_start, 262u);
  ASSERT_EQ(list.num_entries, 4u);
  EXPECT_STREQ(list.entries[0].name, "F241.IMG");
  EXPECT_STREQ(list.entries[3].name, "F244.IMG");

  const FileListAnchor after_last = {
      .kind = kFileListImage,
      .name = "F244.IMG",
  };
  ReadList(&list, "BIG", kFileListScanAfter, &after_last, Accept512);
  EXPECT_EQ(list.num_folder_entries, kTotal);
  EXPECT_EQ(list.window_start, kTotal);
  EXPECT_EQ(list.num_entries, 0u);

  // ScanBefore with lowercase anchor (case-insensitive): entries 19..30.
  const FileListAnchor before_f010 = {
      .kind = kFileListImage,
      .name = "f010.img",
  };
  ReadList(&list, "BIG", kFileListScanBefore, &before_f010, Accept512);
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
  ReadList(&list, "BIG", kFileListScanBefore, &before_d03, Accept512);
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
  ReadList(&list, "BIG", kFileListScanFrom, &from_f150, Accept512);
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
  ReadList(&list, "BIG", kFileListScanFrom, &from_missing, Accept512);
  EXPECT_EQ(list.num_folder_entries, kTotal);
  EXPECT_EQ(list.window_start, 172u);
  ASSERT_EQ(list.num_entries, kFileListWindowSize);
  EXPECT_STREQ(list.entries[0].name, "F151.IMG");
}

TEST_F(FileListTest, LongAndMixedCaseNamesUpTo255CharactersSortAndResolve) {
  ASSERT_EQ(f_mkdir("L"), FR_OK);
  // Create 18 files of length 255 in scrambled order that differ before the
  // 64-character sort_key boundary, plus two 255-character files that share the
  // exact same first 100 and last 100 bytes (differing only in the middle, so
  // both sort_key and shortened display name are identical; ordered stably by
  // dir_index).
  for (int i = 0; i < 18; ++i) {
    const int n = (i * 5 + 3) % 18;
    char head[64];
    const int head_len = std::snprintf(
        head, sizeof(head), "Game Collection Title (1990)(Pub %02d) %c", n,
        n % 2 == 0 ? 'A' : 'a');
    const std::string name =
        std::string(head) +
        std::string(static_cast<size_t>(kFSMaxName - 4 - head_len), 'x') +
        ".img";
    ASSERT_EQ(name.size(), static_cast<size_t>(kFSMaxName));
    WriteFileOfSize(("L/" + name).c_str(), 512);
  }
  const std::string tie_first =
      std::string(100, 'z') + "1" + std::string(150, 'q') + ".img";
  const std::string tie_second =
      std::string(100, 'z') + "0" + std::string(150, 'q') + ".img";
  ASSERT_EQ(tie_first.size(), static_cast<size_t>(kFSMaxName));
  ASSERT_EQ(tie_second.size(), static_cast<size_t>(kFSMaxName));
  WriteFileOfSize(("L/" + tie_first).c_str(), 512);
  WriteFileOfSize(("L/" + tie_second).c_str(), 512);

  // First window: "..", then Pub 00..Pub 10 (11 images).
  FileList list;
  ReadList(&list, "L", kFileListScanFirst, nullptr, Accept512);
  EXPECT_EQ(list.num_folder_entries, 21u);
  ASSERT_EQ(list.num_entries, kFileListWindowSize);
  EXPECT_EQ(list.entries[0].kind, kFileListParent);
  EXPECT_NE(
      std::string(list.entries[1].sort_key).find("Pub 00"), std::string::npos);
  EXPECT_NE(
      std::string(list.entries[11].sort_key).find("Pub 10"), std::string::npos);

  // Resolve full 255-char name for a middle entry in the window (Pub 05).
  char resolved[kFSMaxName + 1];
  ASSERT_TRUE(FileListResolveEntryName(&list, &list.entries[6], resolved));
  EXPECT_EQ(std::strlen(resolved), static_cast<size_t>(kFSMaxName));
  EXPECT_NE(std::string(resolved).find("Pub 05"), std::string::npos);

  // ScanAfter entries[11] reaches Pub 11..Pub 17 and both identical-key
  // 255-char files in stable dir_index order (tie_first before tie_second).
  const FileListAnchor after_10 = {
      .kind = list.entries[11].kind,
      .name = list.entries[11].sort_key,
      .has_dir_index = true,
      .dir_index = list.entries[11].dir_index,
  };
  ReadList(&list, list.path, kFileListScanAfter, &after_10, Accept512);
  EXPECT_EQ(list.window_start, 12u);
  ASSERT_EQ(list.num_entries, 9u);
  ASSERT_TRUE(FileListResolveEntryName(&list, &list.entries[7], resolved));
  EXPECT_STREQ(resolved, tie_first.c_str());
  ASSERT_TRUE(FileListResolveEntryName(&list, &list.entries[8], resolved));
  EXPECT_STREQ(resolved, tie_second.c_str());
  EXPECT_STREQ(list.entries[7].name, list.entries[8].name);
  EXPECT_STREQ(list.entries[7].sort_key, list.entries[8].sort_key);
  EXPECT_LT(list.entries[7].dir_index, list.entries[8].dir_index);

  // ScanAfter tie_first steps cleanly onto tie_second using dir_index.
  const FileListAnchor after_tie_first = {
      .kind = list.entries[7].kind,
      .name = list.entries[7].sort_key,
      .has_dir_index = true,
      .dir_index = list.entries[7].dir_index,
  };
  ReadList(&list, list.path, kFileListScanAfter, &after_tie_first, Accept512);
  EXPECT_EQ(list.window_start, 20u);
  ASSERT_EQ(list.num_entries, 1u);
  ASSERT_TRUE(FileListResolveEntryName(&list, &list.entries[0], resolved));
  EXPECT_STREQ(resolved, tie_second.c_str());

  // Deleting tie_second makes FileListResolveEntryName() return false for its
  // stale entry.
  ASSERT_EQ(f_unlink(("L/" + tie_second).c_str()), FR_OK);
  EXPECT_FALSE(FileListResolveEntryName(&list, &list.entries[0], resolved));
}

TEST_F(FileListTest, Scans200ImageSetsInOnePass) {
  ASSERT_EQ(f_mkdir("SETS"), FR_OK);
  // 20 titles x 10 disks = 200 long-named images sharing >35-character prefixes
  // within each title set.
  for (int title = 0; title < 20; ++title) {
    for (int disk = 1; disk <= 10; ++disk) {
      char name[128];
      std::snprintf(
          name, sizeof(name),
          "SETS/Game Title %02d (1990)(Some Publisher)(Disk %02d of 10).img",
          title, disk);
      WriteFileOfSize(name, 512);
    }
  }

  // Reference: one plain f_readdir() pass over SETS.
  fatfs_test::ResetReadSectorCount();
  DIR dir;
  ASSERT_EQ(f_opendir(&dir, "SETS"), FR_OK);
  FILINFO info;
  uint16_t raw_count = 0;
  while (f_readdir(&dir, &info) == FR_OK && info.fname[0] != '\0') {
    ++raw_count;
  }
  ASSERT_EQ(f_closedir(&dir), FR_OK);
  ASSERT_GE(raw_count, 200u);
  const uint64_t plain_pass_sectors = fatfs_test::ReadSectorCount();
  ASSERT_GT(plain_pass_sectors, 0u);

  // Every scan mode must read essentially the same number of sectors as a
  // single plain f_readdir() pass (never rereading the folder on collisions).
  FileList list;
  fatfs_test::ResetReadSectorCount();
  ReadList(&list, "SETS", kFileListScanFirst, nullptr, Accept512);
  const uint64_t first_sectors = fatfs_test::ReadSectorCount();
  EXPECT_EQ(list.num_folder_entries, 201u);
  EXPECT_LE(first_sectors, plain_pass_sectors + 2);

  fatfs_test::ResetReadSectorCount();
  ReadList(&list, "SETS", kFileListScanLast, nullptr, Accept512);
  const uint64_t last_sectors = fatfs_test::ReadSectorCount();
  EXPECT_EQ(list.window_start, 189u);
  EXPECT_LE(last_sectors, plain_pass_sectors + 2);

  const FileListAnchor before_last_page = {
      .kind = list.entries[0].kind,
      .name = list.entries[0].sort_key,
      .has_dir_index = true,
      .dir_index = list.entries[0].dir_index,
  };
  fatfs_test::ResetReadSectorCount();
  ReadList(&list, "SETS", kFileListScanBefore, &before_last_page, Accept512);
  const uint64_t before_sectors = fatfs_test::ReadSectorCount();
  EXPECT_EQ(list.window_start, 177u);
  EXPECT_LE(before_sectors, plain_pass_sectors + 2);

  const FileListAnchor after_prev_page = {
      .kind = list.entries[11].kind,
      .name = list.entries[11].sort_key,
      .has_dir_index = true,
      .dir_index = list.entries[11].dir_index,
  };
  fatfs_test::ResetReadSectorCount();
  ReadList(&list, "SETS", kFileListScanAfter, &after_prev_page, Accept512);
  const uint64_t after_sectors = fatfs_test::ReadSectorCount();
  EXPECT_EQ(list.window_start, 189u);
  EXPECT_LE(after_sectors, plain_pass_sectors + 2);

  const FileListAnchor from_mid = {
      .kind = kFileListImage,
      .name = "Game Title 10 (1990)(Some Publisher)(Disk 05 of 10).img",
      .dir_index = 0,
  };
  fatfs_test::ResetReadSectorCount();
  ReadList(&list, "SETS", kFileListScanFrom, &from_mid, Accept512);
  const uint64_t from_sectors = fatfs_test::ReadSectorCount();
  EXPECT_EQ(list.window_start, 105u);
  EXPECT_LE(from_sectors, plain_pass_sectors + 2);
}

}  // namespace
