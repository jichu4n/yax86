#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "ff.h"
#include "shared/disk/disk_image.h"
#include "shared/disk/floppy.h"
#include "shared/disk/harddisk.h"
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

class DiskTest : public ::testing::Test {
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

TEST_F(DiskTest, DiskImageNameFormatsAndTruncates) {
  char name[32];
  DiskImageName("yax86/vm/dos/fd1.img", name, 12);
  EXPECT_STREQ(name, "fd1.img");

  DiskImageName("Disk01.IMG", name, 12);
  EXPECT_STREQ(name, "Disk01.IMG");

  DiskImageName("dir/verylongfilename.img", name, 12);
  EXPECT_STREQ(name, "veryl~me.img");

  DiskImageName("dir/Prince of Persia (Disk 1 of 2).img", name, 25);
  EXPECT_STREQ(name, "Prince of Pe~ 1 of 2).img");
}

TEST_F(DiskTest, DiskImageDescribeStatusCoversAllValues) {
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

TEST_F(DiskTest, DiskImageOpenReadWriteAndFlush) {
  CreateSizedFile("test.img", 4096, 0xA5);

  DiskImage image = {};
  EXPECT_EQ(DiskImageOpen(&image, "test.img", 4096, FakeClock), kDiskImageOpen);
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
      DiskImageOpen(&reopened, "test.img", 4096, nullptr), kDiskImageOpen);
  EXPECT_EQ(DiskImageReadByte(&reopened, 0), 0x11);
  EXPECT_EQ(DiskImageReadByte(&reopened, 511), 0x22);
  EXPECT_EQ(DiskImageReadByte(&reopened, 512 + 7), 0x33);
  EXPECT_EQ(DiskImageReadByte(&reopened, 512 + 8), 0xA5);
  DiskImageClose(&reopened);
}

TEST_F(DiskTest, DiskImageReadWriteSectorsSyncsCache) {
  CreateSizedFile("sectors.img", 2048, 0x10);
  DiskImage image = {};
  ASSERT_EQ(
      DiskImageOpen(&image, "sectors.img", 2048, FakeClock), kDiskImageOpen);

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

TEST_F(DiskTest, DiskImageErrorsForMissingAndWrongSize) {
  CreateSizedFile("small.img", 1024, 0x00);
  DiskImage image = {};
  EXPECT_EQ(
      DiskImageOpen(&image, "missing.img", 1024, nullptr), kDiskImageNotFound);
  EXPECT_EQ(
      DiskImageOpen(&image, "small.img", 2048, nullptr), kDiskImageWrongSize);
}

TEST_F(DiskTest, FloppyDrivesOpenBuiltInAndSdImages) {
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

TEST_F(DiskTest, HardDiskDrivesOpenAndReadWrite) {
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
  EXPECT_EQ(hdc.drives[0].geometry.num_cylinders, 306);
  EXPECT_EQ(hdc.drives[0].geometry.num_heads, 4);
  EXPECT_EQ(hdc.drives[0].geometry.num_sectors_per_track, 17);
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

TEST_F(DiskTest, HardDiskDrivesAcceptAnyValidSizeAndReadPartitionTable) {
  // 2MB blank image (2,097,152 bytes = 4,096 sectors -> 60 x 4 x 17).
  constexpr uint32_t k2MBSize = 2u * 1024u * 1024u;
  CreateSizedFile("hd2m.img", k2MBSize, 0x00);

  // 3MB image with a valid 2-head, 17-sector partition table (3,145,728 bytes
  // = 6,144 sectors -> 180 x 2 x 17).
  constexpr uint32_t k3MBSize = 3u * 1024u * 1024u;
  CreateSizedFile("hd3m.img", k3MBSize, 0x00);
  {
    FIL file;
    ASSERT_EQ(f_open(&file, "hd3m.img", FA_READ | FA_WRITE), FR_OK);
    uint8_t mbr[Y_HDC_SECTOR_SIZE] = {};
    mbr[510] = 0x55;
    mbr[511] = 0xAA;
    uint8_t* entry = &mbr[446];
    entry[0] = 0x80;
    // Start CHS: (0, 1, 1) -> LBA 17.
    entry[1] = 1;
    entry[2] = 1;
    entry[3] = 0;
    entry[4] = 0x01;
    // End CHS: (179, 1, 17) -> LBA 6,119.
    entry[5] = 1;
    entry[6] = 17;
    entry[7] = 179;
    // Start LBA = 17, num_sectors = 6119 - 17 + 1 = 6103.
    entry[8] = 17;
    entry[12] = static_cast<uint8_t>(6103u & 0xFFu);
    entry[13] = static_cast<uint8_t>((6103u >> 8) & 0xFFu);
    UINT written = 0;
    ASSERT_EQ(f_write(&file, mbr, sizeof(mbr), &written), FR_OK);
    ASSERT_EQ(written, sizeof(mbr));
    ASSERT_EQ(f_close(&file), FR_OK);
  }

  HardDiskDrives drives = {};
  const char* paths[kNumHardDisks] = {"hd2m.img", "hd3m.img"};
  HardDiskDrivesOpen(&drives, paths, kDiskImageOpen, nullptr);
  ASSERT_EQ(
      HardDiskDrivesGetImage(&drives, kHardDisk1)->status, kDiskImageOpen);
  ASSERT_EQ(
      HardDiskDrivesGetImage(&drives, kHardDisk2)->status, kDiskImageOpen);

  YHDCState hdc = {};
  YHDCInit(&hdc);
  HardDiskDrivesAttachDrives(&drives, &hdc);
  EXPECT_TRUE(hdc.drives[0].is_present);
  EXPECT_EQ(hdc.drives[0].geometry.num_cylinders, 60);
  EXPECT_EQ(hdc.drives[0].geometry.num_heads, 4);
  EXPECT_EQ(hdc.drives[0].geometry.num_sectors_per_track, 17);

  EXPECT_TRUE(hdc.drives[1].is_present);

  EXPECT_EQ(hdc.drives[1].geometry.num_cylinders, 180);
  EXPECT_EQ(hdc.drives[1].geometry.num_heads, 2);
  EXPECT_EQ(hdc.drives[1].geometry.num_sectors_per_track, 17);

  DiskImageClose(&drives.images[kHardDisk1]);
  DiskImageClose(&drives.images[kHardDisk2]);

  // Floppy-sized and non-sector-aligned files are refused with WrongSize.
  CreateSizedFile("floppy.img", Y_FDC_MAX_IMAGE_SIZE, 0x00);
  CreateSizedFile("unalign.img", k2MBSize + 1, 0x00);
  const char* bad_paths[kNumHardDisks] = {"floppy.img", "unalign.img"};
  HardDiskDrives bad = {};
  HardDiskDrivesOpen(&bad, bad_paths, kDiskImageOpen, nullptr);
  EXPECT_EQ(
      HardDiskDrivesGetImage(&bad, kHardDisk1)->status, kDiskImageWrongSize);
  EXPECT_EQ(
      HardDiskDrivesGetImage(&bad, kHardDisk2)->status, kDiskImageWrongSize);
}

TEST(HardDiskSizingTest, BlankSizeForMBAndSizeInMBCoverFullRange) {
  EXPECT_EQ(HardDiskBlankSizeForMB(0), 0u);
  EXPECT_EQ(HardDiskBlankSizeForMB(1), 0u);
  EXPECT_EQ(HardDiskBlankSizeForMB(505), 0u);
  EXPECT_EQ(HardDiskBlankSizeForMB(1000), 0u);

  // Typing 10 gives 301 x 4 x 17 = 10,479,616 bytes.
  EXPECT_EQ(HardDiskBlankSizeForMB(10), 301u * 4u * 17u * 512u);
  // Default 20MB gives 602 x 4 x 17 = 20,959,232 bytes.
  EXPECT_EQ(HardDiskBlankSizeForMB(20), 602u * 4u * 17u * 512u);
  // Maximum 504MB gives exact 1024 x 16 x 63 = 528,482,304 bytes.
  EXPECT_EQ(HardDiskBlankSizeForMB(504), Y_HDC_MAX_IMAGE_SIZE);

  for (uint16_t mb = kHardDiskMinBlankMB; mb <= kHardDiskMaxBlankMB; ++mb) {
    const uint32_t size = HardDiskBlankSizeForMB(mb);
    ASSERT_TRUE(YHDCIsValidImageSize(size)) << "mb=" << mb;
    YHDCDriveGeometry geom = {};
    ASSERT_TRUE(YHDCGeometryForSize(size, &geom)) << "mb=" << mb;
    EXPECT_EQ(YHDCGeometryImageSize(&geom), size) << "mb=" << mb;
    EXPECT_EQ(HardDiskSizeInMB(size), mb) << "mb=" << mb;
    const uint32_t cyl_bytes = YHDCGeometryCylinderSize(&geom);
    EXPECT_GT(cyl_bytes, 0u) << "mb=" << mb;
    EXPECT_LE(cyl_bytes, size) << "mb=" << mb;
    EXPECT_EQ(size % cyl_bytes, 0u) << "mb=" << mb;
  }
}

}  // namespace
