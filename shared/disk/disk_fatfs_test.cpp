#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "ff.h"
#include "shared/disk/disk_image_fatfs.h"
#include "shared/disk/floppy_fatfs.h"
#include "shared/disk/harddisk_fatfs.h"
#include "shared/fs/fatfs_test_disk.h"

namespace {

uint64_t g_fake_clock_us = 0;

uint64_t FakeClock() {
  g_fake_clock_us += 100;
  return g_fake_clock_us;
}

void CreateSizedFile(const char* path, uint32_t size, uint8_t fill) {
  FIL file;
  ASSERT_EQ(f_open(&file, path, FA_CREATE_ALWAYS | FA_WRITE), FR_OK);
  std::vector<uint8_t> chunk(4096, fill);
  uint32_t remaining = size;
  while (remaining > 0) {
    UINT to_write =
        remaining < chunk.size() ? remaining : static_cast<UINT>(chunk.size());
    UINT written = 0;
    ASSERT_EQ(f_write(&file, chunk.data(), to_write, &written), FR_OK);
    ASSERT_EQ(written, to_write);
    remaining -= to_write;
  }
  ASSERT_EQ(f_close(&file), FR_OK);
}

class DiskFatFsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    g_fake_clock_us = 0;
    fatfs_test::FormatFreshFat16Disk();
    ASSERT_EQ(f_mount(&volume_, "", 1), FR_OK);
  }

  void TearDown() override {
    f_mount(nullptr, "", 0);
    fatfs_test::EjectDisk();
  }

  FATFS volume_{};
};

TEST_F(DiskFatFsTest, DiskImageNameFormatsAndTruncates) {
  char name[kDiskImageNameLength + 1];
  DiskImageName("yax86/vm/dos/fd1.img", name);
  EXPECT_STREQ(name, "FD1.IMG");

  DiskImageName("disk01.img", name);
  EXPECT_STREQ(name, "DISK01.IMG");

  DiskImageName("dir/verylongfilename.img", name);
  EXPECT_STREQ(name, "VERYLONGFIL~");
}

TEST_F(DiskFatFsTest, DiskImageDescribeStatusCoversAllValues) {
  EXPECT_STREQ(DiskImageDescribeStatus(kDiskImageOpen), "open");
  EXPECT_STREQ(DiskImageDescribeStatus(kDiskImageNoCard), "no SD card");
  EXPECT_STREQ(DiskImageDescribeStatus(kDiskImageNotFound), "no image");
  EXPECT_STREQ(
      DiskImageDescribeStatus(kDiskImageWrongSize), "image is the wrong size");
  EXPECT_STREQ(
      DiskImageDescribeStatus(kDiskImageIncompatibleDrive),
      "wrong disk type for drive");
  EXPECT_STREQ(DiskImageDescribeStatus(kDiskImageEjected), "ejected");
}

TEST_F(DiskFatFsTest, DiskImageOpenReadWriteAndFlush) {
  CreateSizedFile("test.img", 4096, 0xA5);

  DiskImage image = {};
  EXPECT_EQ(
      DiskImageFatFsOpen(&image, "test.img", 4096, FakeClock), kDiskImageOpen);
  EXPECT_EQ(image.status, kDiskImageOpen);
  EXPECT_TRUE(image.uses_fast_seek);
  EXPECT_EQ(image.size, 4096u);

  EXPECT_EQ(DiskImageReadByte(&image, 0), 0xA5);
  EXPECT_EQ(DiskImageReadByte(&image, 511), 0xA5);
  // Same sector stays cached without another card read.
  EXPECT_EQ(image.stats.num_sector_reads, 1u);
  EXPECT_GT(image.stats.read_us, 0u);
  // Out-of-bounds read returns open bus.
  EXPECT_EQ(DiskImageReadByte(&image, 4096), 0xFF);

  // Writing the last byte of a sector flushes immediately.
  DiskImageWriteByte(&image, 0, 0x11);
  EXPECT_EQ(image.stats.num_sector_writes, 0u);
  DiskImageWriteByte(&image, 511, 0x22);
  EXPECT_EQ(image.stats.num_sector_writes, 1u);
  EXPECT_GT(image.stats.write_us, 0u);

  // Partial write in sector 1 flushes on close.
  DiskImageWriteByte(&image, 512 + 7, 0x33);
  EXPECT_EQ(image.stats.num_sector_writes, 1u);
  DiskImageClose(&image);
  EXPECT_EQ(image.status, kDiskImageEjected);
  EXPECT_EQ(image.stats.num_sector_writes, 2u);

  // Reopen and confirm writes persisted.
  DiskImage reopened = {};
  EXPECT_EQ(
      DiskImageFatFsOpen(&reopened, "test.img", 4096, nullptr), kDiskImageOpen);
  EXPECT_EQ(DiskImageReadByte(&reopened, 0), 0x11);
  EXPECT_EQ(DiskImageReadByte(&reopened, 511), 0x22);
  EXPECT_EQ(DiskImageReadByte(&reopened, 512 + 7), 0x33);
  EXPECT_EQ(DiskImageReadByte(&reopened, 512 + 8), 0xA5);
  DiskImageClose(&reopened);
}

TEST_F(DiskFatFsTest, DiskImageReadWriteSectorsSyncsCache) {
  CreateSizedFile("sectors.img", 2048, 0x10);
  DiskImage image = {};
  ASSERT_EQ(
      DiskImageFatFsOpen(&image, "sectors.img", 2048, FakeClock),
      kDiskImageOpen);

  // Dirty byte in sector 0 must be flushed before ReadSectors reads it.
  DiskImageWriteByte(&image, 10, 0x77);
  uint8_t buf[1024] = {};
  ASSERT_TRUE(DiskImageReadSectors(&image, 0, buf, 2));
  EXPECT_EQ(buf[10], 0x77);
  EXPECT_EQ(buf[512], 0x10);

  // WriteSectors invalidates cached sector 0.
  std::memset(buf, 0x5A, sizeof(buf));
  ASSERT_TRUE(DiskImageWriteSectors(&image, 0, buf, 2));
  EXPECT_EQ(DiskImageReadByte(&image, 10), 0x5A);
  EXPECT_EQ(DiskImageReadByte(&image, 600), 0x5A);

  // Out-of-range sector access fails cleanly.
  EXPECT_FALSE(DiskImageReadSectors(&image, 4, buf, 1));
  EXPECT_FALSE(DiskImageWriteSectors(&image, 3, buf, 2));
  DiskImageClose(&image);
}

TEST_F(DiskFatFsTest, DiskImageErrorsForMissingAndWrongSize) {
  CreateSizedFile("small.img", 1024, 0x00);
  DiskImage image = {};
  EXPECT_EQ(
      DiskImageFatFsOpen(&image, "missing.img", 1024, nullptr),
      kDiskImageNotFound);
  EXPECT_EQ(
      DiskImageFatFsOpen(&image, "small.img", 2048, nullptr),
      kDiskImageWrongSize);
}

TEST_F(DiskFatFsTest, FloppyDrivesOpenBuiltInAndSdImages) {
  static const uint8_t kBuiltInData[16] = {0xEB, 0x3C, 0x90, 0x4D, 0x53, 0x44};
  const FloppyBuiltIn built_in = {kBuiltInData, sizeof(kBuiltInData)};
  const YFDCDriveType default_types[kNumFloppyDrives] = {
      Y_FDC_DRIVE_TYPE_360KB, Y_FDC_DRIVE_TYPE_1440KB};

  // Built-in mode when card has no VM.
  FloppyDrives drives = {};
  const char* empty_paths[kNumFloppyDrives] = {"", ""};
  DiskImageStatus opened[kNumFloppyDrives] = {};
  FloppyDrivesOpen(
      &drives, empty_paths, default_types, built_in, /*is_built_in=*/true,
      kDiskImageOpen, FakeClock, opened);
  EXPECT_EQ(opened[kFloppyDriveA], kDiskImageNotFound);
  EXPECT_EQ(
      FloppyDrivesGetImage(&drives, kFloppyDriveA)->status, kDiskImageNotFound);
  EXPECT_EQ(FloppyDrivesReadByte(&drives, kFloppyDriveA, 0), 0xEB);
  EXPECT_EQ(FloppyDrivesReadByte(&drives, kFloppyDriveA, 100), 0xFF);
  // Writes to built-in are dropped.
  FloppyDrivesWriteByte(&drives, kFloppyDriveA, 0, 0x00);
  EXPECT_EQ(FloppyDrivesReadByte(&drives, kFloppyDriveA, 0), 0xEB);
  DiskImageClose(&drives.images[kFloppyDriveA]);
  DiskImageClose(&drives.images[kFloppyDriveB]);

  // SD-backed 360KB and 1.44MB images plus drive compatibility check.
  CreateSizedFile("fd360.img", Y_FDC_FORMAT_360KB_IMAGE_SIZE, 0x36);
  CreateSizedFile("fd144.img", Y_FDC_FORMAT_1440KB_IMAGE_SIZE, 0x44);

  const char* sd_paths[kNumFloppyDrives] = {"fd360.img", "fd144.img"};
  FloppyDrivesOpen(
      &drives, sd_paths, default_types, built_in, /*is_built_in=*/false,
      kDiskImageOpen, FakeClock, opened);
  EXPECT_EQ(opened[kFloppyDriveA], kDiskImageOpen);
  EXPECT_EQ(opened[kFloppyDriveB], kDiskImageOpen);
  EXPECT_EQ(FloppyDrivesDriveHolding(&drives, "FD360.IMG"), kFloppyDriveA);
  EXPECT_EQ(FloppyDrivesDriveHolding(&drives, "fd144.img"), kFloppyDriveB);
  EXPECT_EQ(FloppyDrivesReadByte(&drives, kFloppyDriveA, 0), 0x36);
  EXPECT_EQ(FloppyDrivesReadByte(&drives, kFloppyDriveB, 0), 0x44);

  // Trying to insert a 1.44MB image into a 360KB drive fails cleanly.
  YFDCState fdc = {};
  YFDCInit(&fdc);
  FloppyDrivesAttachDisks(&drives, &fdc);
  EXPECT_EQ(
      FloppyDrivesInsertImage(
          &drives, &fdc, kFloppyDriveA, "fd144.img", kDiskImageOpen),
      kDiskImageIncompatibleDrive);
  EXPECT_EQ(
      FloppyDrivesGetImage(&drives, kFloppyDriveA)->status, kDiskImageEjected);

  // Re-inserting 360KB image succeeds.
  EXPECT_EQ(
      FloppyDrivesInsertImage(
          &drives, &fdc, kFloppyDriveA, "fd360.img", kDiskImageOpen),
      kDiskImageOpen);
  FloppyDrivesEject(&drives, &fdc, kFloppyDriveA);
  FloppyDrivesEject(&drives, &fdc, kFloppyDriveB);
}

TEST_F(DiskFatFsTest, HardDiskDrivesOpenAndReadWrite) {
  CreateSizedFile("hd1.img", Y_HDC_GEOMETRY_10MB_IMAGE_SIZE, 0xCC);
  HardDiskDrives drives = {};
  const char* paths[kNumHardDisks] = {"hd1.img", ""};
  HardDiskDrivesOpen(&drives, paths, kDiskImageOpen, FakeClock);

  EXPECT_EQ(
      HardDiskDrivesGetImage(&drives, kHardDisk1)->status, kDiskImageOpen);
  EXPECT_EQ(
      HardDiskDrivesGetImage(&drives, kHardDisk2)->status, kDiskImageEjected);
  EXPECT_EQ(HardDiskDrivesReadByte(&drives, kHardDisk1, 0), 0xCC);

  HardDiskDrivesWriteByte(&drives, kHardDisk1, 511, 0x99);
  EXPECT_EQ(HardDiskDrivesReadByte(&drives, kHardDisk1, 511), 0x99);
  EXPECT_EQ(
      HardDiskDrivesGetImage(&drives, kHardDisk1)->stats.num_sector_writes, 1u);

  YHDCState hdc = {};
  YHDCInit(&hdc);
  HardDiskDrivesAttachDrives(&drives, &hdc);
  EXPECT_TRUE(hdc.drives[0].is_present);
  EXPECT_FALSE(hdc.drives[1].is_present);
  DiskImageClose(&drives.images[kHardDisk1]);

  // Reopen in a fresh instance to confirm the sector write reached the volume.
  HardDiskDrives reopened = {};
  HardDiskDrivesOpen(&reopened, paths, kDiskImageOpen, nullptr);
  ASSERT_EQ(
      HardDiskDrivesGetImage(&reopened, kHardDisk1)->status, kDiskImageOpen);
  EXPECT_EQ(HardDiskDrivesReadByte(&reopened, kHardDisk1, 0), 0xCC);
  EXPECT_EQ(HardDiskDrivesReadByte(&reopened, kHardDisk1, 511), 0x99);
  DiskImageClose(&reopened.images[kHardDisk1]);
}

}  // namespace
