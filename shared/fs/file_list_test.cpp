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
    fatfs_test::FormatFreshFat12Disk();
    ASSERT_EQ(f_mount(&volume_, "", 1), FR_OK);
  }

  void TearDown() override { f_mount(nullptr, "", 0); }

  void WriteFileOfSize(const char* path, uint32_t size) {
    FIL file;
    ASSERT_EQ(f_open(&file, path, FA_WRITE | FA_CREATE_ALWAYS), FR_OK);
    uint8_t buf[256] = {};
    uint32_t left = size;
    while (left > 0) {
      const UINT chunk = left < sizeof(buf) ? left : sizeof(buf);
      UINT written = 0;
      ASSERT_EQ(f_write(&file, buf, chunk, &written), FR_OK);
      ASSERT_EQ(written, chunk);
      left -= chunk;
    }
    ASSERT_EQ(f_close(&file), FR_OK);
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
  FileListRead(&list, "yax86", Accept512Or1024, nullptr, true);

  EXPECT_TRUE(list.is_readable);
  EXPECT_FALSE(list.is_truncated);
  EXPECT_STREQ(list.path, "yax86");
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
  FileListRead(&list, "range", AcceptMultipleOf512Above512, nullptr, true);
  EXPECT_TRUE(list.is_readable);
  ASSERT_EQ(list.num_entries, 3u);
  EXPECT_EQ(list.entries[0].kind, kFileListParent);
  EXPECT_STREQ(list.entries[1].name, "MID1.IMG");
  EXPECT_EQ(list.entries[1].size, 1024u);
  EXPECT_STREQ(list.entries[2].name, "MID2.IMG");
  EXPECT_EQ(list.entries[2].size, 1536u);
}

TEST_F(FileListTest, RootHasNoParentAndUnmountedLeavesUnreadable) {
  ASSERT_EQ(f_mkdir("IMAGES"), FR_OK);

  FileList root_list;
  FileListRead(&root_list, "", Accept512, nullptr, true);
  EXPECT_TRUE(root_list.is_readable);
  ASSERT_EQ(root_list.num_entries, 1u);
  EXPECT_EQ(root_list.entries[0].kind, kFileListFolder);
  EXPECT_STREQ(root_list.entries[0].name, "IMAGES");

  FileList unmounted;
  FileListRead(&unmounted, "images", Accept512, nullptr, false);
  EXPECT_FALSE(unmounted.is_readable);
  ASSERT_EQ(unmounted.num_entries, 1u);
  EXPECT_EQ(unmounted.entries[0].kind, kFileListParent);
}

TEST_F(FileListTest, TruncatesAtMaxEntries) {
  ASSERT_EQ(f_mkdir("MANY"), FR_OK);
  for (int i = 0; i < kFileListMaxEntries + 4; ++i) {
    char path[32];
    std::snprintf(path, sizeof(path), "MANY/F%02d.IMG", i);
    WriteFileOfSize(path, 512);
  }
  FileList list;
  FileListRead(&list, "MANY", Accept512, nullptr, true);
  EXPECT_TRUE(list.is_readable);
  EXPECT_TRUE(list.is_truncated);
  EXPECT_EQ(list.num_entries, kFileListMaxEntries);
  EXPECT_EQ(list.entries[0].kind, kFileListParent);
}

}  // namespace
