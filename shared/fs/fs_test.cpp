#include "shared/fs/fs.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "shared/fs/fatfs_test_disk.h"

namespace {

class FSTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fatfs_test::FormatFreshFat12Disk();
    ASSERT_EQ(f_mount(&volume_, "", 1), FR_OK);
  }

  void TearDown() override { f_mount(nullptr, "", 0); }

  void WriteFile(const char* path, const char* content) {
    FIL file;
    ASSERT_EQ(f_open(&file, path, FA_WRITE | FA_CREATE_ALWAYS), FR_OK);
    UINT written = 0;
    const UINT len = static_cast<UINT>(std::strlen(content));
    ASSERT_EQ(f_write(&file, content, len, &written), FR_OK);
    ASSERT_EQ(written, len);
    ASSERT_EQ(f_close(&file), FR_OK);
  }

  std::string ReadFile(const char* path) {
    FIL file;
    EXPECT_EQ(f_open(&file, path, FA_READ), FR_OK);
    char buf[1024] = {};
    UINT read = 0;
    EXPECT_EQ(f_read(&file, buf, sizeof(buf) - 1, &read), FR_OK);
    EXPECT_EQ(f_close(&file), FR_OK);
    return std::string(buf, read);
  }

  FATFS volume_{};
};

bool CollectNames(const FILINFO* info, void* context) {
  auto* names = static_cast<std::vector<std::string>*>(context);
  names->push_back(info->fname);
  return true;
}

TEST_F(FSTest, ExistsListSizeCopyAndDelete) {
  ASSERT_EQ(f_mkdir("SRC"), FR_OK);
  ASSERT_EQ(f_mkdir("SRC/SUB"), FR_OK);
  WriteFile("SRC/VM.CFG", "memory_kb=640\n");
  WriteFile("SRC/SUB/DATA.BIN", "0123456789");

  EXPECT_TRUE(FSExists("SRC"));
  EXPECT_TRUE(FSExists("src/vm.cfg"));
  EXPECT_FALSE(FSExists("SRC/MISSING.CFG"));

  uint32_t file_size = 0;
  EXPECT_TRUE(FSFileSize("src/vm.cfg", &file_size));
  EXPECT_EQ(file_size, std::strlen("memory_kb=640\n"));
  EXPECT_FALSE(FSFileSize("SRC", &file_size));
  EXPECT_FALSE(FSFileSize("SRC/MISSING.CFG", &file_size));

  std::vector<std::string> names;
  EXPECT_EQ(FSListFolder("SRC", CollectNames, &names), FR_OK);
  std::sort(names.begin(), names.end());
  ASSERT_EQ(names.size(), 2u);
  EXPECT_EQ(names[0], "SUB");
  EXPECT_EQ(names[1], "VM.CFG");

  const uint64_t expected_size = std::strlen("memory_kb=640\n") + 10u;
  EXPECT_EQ(FSFolderSize("SRC"), expected_size);
  // SRC + SUB (2 folders) + VM.CFG + DATA.BIN (2 files) = 4 x 512-byte
  // clusters.
  EXPECT_EQ(FSFolderAllocatedSize("SRC", 512), 4u * 512u);

  uint8_t scratch[512];
  FSTransfer transfer = {};
  transfer.buffer = scratch;
  transfer.buffer_size = sizeof(scratch);
  transfer.total = expected_size;
  EXPECT_EQ(FSCopyFolder("SRC", "DST", &transfer), FR_OK);
  EXPECT_EQ(transfer.done, expected_size);
  EXPECT_EQ(FSFolderSize("DST"), expected_size);
  EXPECT_EQ(ReadFile("DST/VM.CFG"), "memory_kb=640\n");
  EXPECT_EQ(ReadFile("DST/SUB/DATA.BIN"), "0123456789");

  // Delete SRC with VM.CFG deleted last.
  EXPECT_EQ(FSDeleteFolder("SRC", "vm.cfg"), FR_OK);
  EXPECT_FALSE(FSExists("SRC"));
  EXPECT_TRUE(FSExists("DST/VM.CFG"));
}

TEST_F(FSTest, WriteZerosCreatesExactSizeZeroFile) {
  uint8_t scratch[512];
  std::memset(scratch, 0xAA, sizeof(scratch));
  FSTransfer transfer = {};
  transfer.buffer = scratch;
  transfer.buffer_size = sizeof(scratch);
  transfer.total = 1200;

  EXPECT_EQ(FSWriteZeros("ZERO.IMG", 1200, &transfer), FR_OK);
  EXPECT_EQ(transfer.done, 1200u);

  FILINFO info;
  ASSERT_EQ(f_stat("ZERO.IMG", &info), FR_OK);
  EXPECT_EQ(info.fsize, 1200u);

  FIL file;
  ASSERT_EQ(f_open(&file, "ZERO.IMG", FA_READ), FR_OK);
  uint8_t verify[1200];
  UINT read = 0;
  ASSERT_EQ(f_read(&file, verify, sizeof(verify), &read), FR_OK);
  ASSERT_EQ(f_close(&file), FR_OK);
  ASSERT_EQ(read, 1200u);
  for (uint8_t b : verify) {
    EXPECT_EQ(b, 0u);
  }
}

TEST_F(FSTest, FreeSpaceReflectsWrites) {
  uint64_t free_before = 0;
  uint32_t cluster_size = 0;
  ASSERT_EQ(FSFreeSpace(&free_before, &cluster_size), FR_OK);
  EXPECT_EQ(cluster_size, 512u);
  EXPECT_GT(free_before, 100u * 1024u);

  uint8_t scratch[512];
  FSTransfer transfer = {.buffer = scratch, .buffer_size = sizeof(scratch)};
  ASSERT_EQ(FSWriteZeros("TEN.BIN", 4096, &transfer), FR_OK);

  uint64_t free_after = 0;
  ASSERT_EQ(FSFreeSpace(&free_after, nullptr), FR_OK);
  EXPECT_EQ(free_before - free_after, 4096u);
}

TEST_F(FSTest, AllocateBlankFileExpandsContiguouslyAndZeroesPrefix) {
  // Fill clusters with a non-zero pattern and delete the file so f_expand()
  // reuses non-zero media blocks.
  {
    FIL seed;
    ASSERT_EQ(f_open(&seed, "SEED.BIN", FA_WRITE | FA_CREATE_ALWAYS), FR_OK);
    std::vector<uint8_t> pattern(16384, 0xA5);
    UINT written = 0;
    ASSERT_EQ(
        f_write(
            &seed, pattern.data(), static_cast<UINT>(pattern.size()), &written),
        FR_OK);
    ASSERT_EQ(written, pattern.size());
    ASSERT_EQ(f_close(&seed), FR_OK);
    ASSERT_EQ(f_unlink("SEED.BIN"), FR_OK);
    // Remount so FatFs's next-cluster hint restarts at cluster 2 and reuses
    // the seeded clusters.
    ASSERT_EQ(f_mount(nullptr, "", 0), FR_OK);
    ASSERT_EQ(f_mount(&volume_, "", 1), FR_OK);
  }

  uint8_t scratch[512];
  std::memset(scratch, 0xFF, sizeof(scratch));
  FSTransfer transfer = {
      .buffer = scratch,
      .buffer_size = sizeof(scratch),
      .total = 16384,
  };
  ASSERT_EQ(FSAllocateBlankFile("HD.IMG", 16384, 4096, &transfer), FR_OK);
  EXPECT_EQ(transfer.done, 16384u);

  FILINFO info;
  ASSERT_EQ(f_stat("HD.IMG", &info), FR_OK);
  EXPECT_EQ(info.fsize, 16384u);

  FIL file;
  ASSERT_EQ(f_open(&file, "HD.IMG", FA_READ), FR_OK);
  DWORD cltbl[8] = {8};
  file.cltbl = cltbl;
  ASSERT_EQ(f_lseek(&file, CREATE_LINKMAP), FR_OK);
  // 1 contiguous fragment uses 4 entries: count, start, length, terminator.
  EXPECT_EQ(cltbl[0], 4u);
  file.cltbl = nullptr;

  std::vector<uint8_t> data(16384);
  UINT read = 0;
  ASSERT_EQ(
      f_read(&file, data.data(), static_cast<UINT>(data.size()), &read), FR_OK);
  ASSERT_EQ(f_close(&file), FR_OK);
  ASSERT_EQ(read, data.size());

  for (size_t i = 0; i < 4096; ++i) {
    ASSERT_EQ(data[i], 0u) << "offset " << i;
  }
  bool has_nonzero_tail = false;
  for (size_t i = 4096; i < data.size(); ++i) {
    if (data[i] == 0xA5) {
      has_nonzero_tail = true;
      break;
    }
  }
  EXPECT_TRUE(has_nonzero_tail);
}

TEST_F(FSTest, AllocateBlankFileFallsBackToZerosWhenFragmented) {
  // Fill the 128KB FAT12 disk with 1KB files, then delete alternating files so
  // plenty of total space is free but no contiguous run reaches 8KB.
  uint8_t block[1024];
  std::memset(block, 0x5A, sizeof(block));
  int num_files = 0;
  for (int i = 0; i < 100; ++i) {
    char name[16];
    std::snprintf(name, sizeof(name), "F%03d.BIN", i);
    FIL file;
    if (f_open(&file, name, FA_WRITE | FA_CREATE_NEW) != FR_OK) {
      break;
    }
    UINT written = 0;
    const FRESULT res = f_write(&file, block, sizeof(block), &written);
    f_close(&file);
    if (res != FR_OK || written < sizeof(block)) {
      f_unlink(name);
      break;
    }
    ++num_files;
  }
  ASSERT_GT(num_files, 30);
  for (int i = 0; i < num_files; i += 2) {
    char name[16];
    std::snprintf(name, sizeof(name), "F%03d.BIN", i);
    ASSERT_EQ(f_unlink(name), FR_OK);
  }

  uint8_t scratch[512];
  FSTransfer transfer = {
      .buffer = scratch,
      .buffer_size = sizeof(scratch),
      .total = 8192,
  };
  ASSERT_EQ(FSAllocateBlankFile("FRAG.IMG", 8192, 1024, &transfer), FR_OK);
  EXPECT_EQ(transfer.done, 8192u);

  FIL file;
  ASSERT_EQ(f_open(&file, "FRAG.IMG", FA_READ), FR_OK);
  std::vector<uint8_t> data(8192);
  UINT read = 0;
  ASSERT_EQ(
      f_read(&file, data.data(), static_cast<UINT>(data.size()), &read), FR_OK);
  ASSERT_EQ(f_close(&file), FR_OK);
  ASSERT_EQ(read, data.size());
  for (size_t i = 0; i < data.size(); ++i) {
    ASSERT_EQ(data[i], 0u) << "offset " << i;
  }
}

TEST_F(FSTest, DescribeResultCoversCommonErrors) {
  EXPECT_STREQ(FSDescribeResult(FR_DENIED), "the card is full");
  EXPECT_STREQ(FSDescribeResult(FR_EXIST), "it is already there");
  EXPECT_STREQ(FSDescribeResult(FR_NO_FILE), "it is not there");
  EXPECT_STREQ(FSDescribeResult(FR_NO_PATH), "it is not there");
  EXPECT_STREQ(FSDescribeResult(FR_WRITE_PROTECTED), "the card is locked");
  EXPECT_STREQ(FSDescribeResult(FR_INVALID_NAME), "a path would be too long");
  EXPECT_STREQ(FSDescribeResult(FR_DISK_ERR), "the card failed");
}

}  // namespace
