#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>

#include "fdc.h"
#include "hdc.h"

namespace {

static_assert(
    Y_HDC_MIN_IMAGE_SIZE == Y_FDC_MAX_IMAGE_SIZE + Y_HDC_SECTOR_SIZE,
    "Y_HDC_MIN_IMAGE_SIZE must stay one sector past the largest floppy size");

void WriteLE32(uint8_t* dst, uint32_t value) {
  dst[0] = static_cast<uint8_t>(value & 0xFFu);
  dst[1] = static_cast<uint8_t>((value >> 8) & 0xFFu);
  dst[2] = static_cast<uint8_t>((value >> 16) & 0xFFu);
  dst[3] = static_cast<uint8_t>((value >> 24) & 0xFFu);
}

void WriteCHS(uint8_t* dst, uint16_t cyl, uint8_t head, uint8_t sector) {
  dst[0] = head;
  dst[1] = static_cast<uint8_t>(((cyl >> 2) & 0xC0u) | (sector & 0x3Fu));
  dst[2] = static_cast<uint8_t>(cyl & 0xFFu);
}

// Builds a single-partition MBR entry starting at cylinder 0, head 1, sector 1
// (as MS-DOS FDISK does) and ending at the last sector of end_cyl (inclusive).
void WriteFdiskPartition(
    uint8_t mbr[Y_HDC_SECTOR_SIZE], uint8_t slot, uint8_t type,
    const YHDCDriveGeometry& geom, uint16_t start_cyl, uint8_t start_head,
    uint8_t start_sector, uint16_t end_cyl) {
  mbr[510] = 0x55;
  mbr[511] = 0xAA;
  uint8_t* entry = &mbr[446 + slot * 16];
  entry[0] = slot == 0 ? 0x80 : 0x00;
  WriteCHS(&entry[1], start_cyl, start_head, start_sector);
  entry[4] = type;
  const uint8_t end_head = static_cast<uint8_t>(geom.num_heads - 1);
  const uint8_t end_sector = geom.num_sectors_per_track;
  WriteCHS(&entry[5], end_cyl, end_head, end_sector);
  const uint32_t start_lba =
      (static_cast<uint32_t>(start_cyl) * geom.num_heads + start_head) *
          geom.num_sectors_per_track +
      (start_sector - 1);
  const uint32_t end_lba =
      (static_cast<uint32_t>(end_cyl) * geom.num_heads + end_head) *
          geom.num_sectors_per_track +
      (end_sector - 1);
  WriteLE32(&entry[8], start_lba);
  WriteLE32(&entry[12], end_lba - start_lba + 1);
}

TEST(HDCGeometryTest, SizeLimits) {
  // Floppy sizes and anything <= 1.44MB are rejected.
  EXPECT_FALSE(YHDCIsValidImageSize(0));
  EXPECT_FALSE(YHDCIsValidImageSize(Y_FDC_FORMAT_360KB_IMAGE_SIZE));
  EXPECT_FALSE(YHDCIsValidImageSize(Y_FDC_FORMAT_720KB_IMAGE_SIZE));
  EXPECT_FALSE(YHDCIsValidImageSize(Y_FDC_FORMAT_1200KB_IMAGE_SIZE));
  EXPECT_FALSE(YHDCIsValidImageSize(Y_FDC_MAX_IMAGE_SIZE));

  // Non-multiple of 512 bytes is rejected.
  EXPECT_FALSE(YHDCIsValidImageSize(Y_HDC_MIN_IMAGE_SIZE + 1));
  EXPECT_FALSE(YHDCIsValidImageSize(Y_HDC_MIN_IMAGE_SIZE + 511));
  EXPECT_FALSE(YHDCIsValidImageSize(Y_HDC_MAX_IMAGE_SIZE - 1));

  // Above 504MB is rejected.
  EXPECT_FALSE(YHDCIsValidImageSize(Y_HDC_MAX_IMAGE_SIZE + Y_HDC_SECTOR_SIZE));
  EXPECT_FALSE(YHDCIsValidImageSize(0xFFFFFE00u));

  // Minimum and maximum accepted sizes succeed.
  EXPECT_TRUE(YHDCIsValidImageSize(Y_HDC_MIN_IMAGE_SIZE));
  EXPECT_TRUE(YHDCIsValidImageSize(Y_HDC_GEOMETRY_10MB_IMAGE_SIZE));
  EXPECT_TRUE(YHDCIsValidImageSize(Y_HDC_MAX_IMAGE_SIZE));

  EXPECT_EQ(YHDCGeometryImageSize(nullptr), 0u);
  EXPECT_EQ(YHDCGeometryCylinderSize(nullptr), 0u);

  YHDCDriveGeometry geom = {};
  EXPECT_FALSE(YHDCGeometryForSize(Y_FDC_MAX_IMAGE_SIZE, &geom));
  EXPECT_FALSE(
      YHDCGeometryForSize(Y_HDC_MAX_IMAGE_SIZE + Y_HDC_SECTOR_SIZE, &geom));
  EXPECT_FALSE(YHDCGeometryForSize(Y_HDC_MIN_IMAGE_SIZE + 1, &geom));
  EXPECT_FALSE(YHDCGeometryForSize(Y_HDC_GEOMETRY_10MB_IMAGE_SIZE, nullptr));
}

TEST(HDCGeometryTest, ComputedPeriodDriveSizes) {
  YHDCDriveGeometry geom = {};

  // 10MB ST-412: 306 x 4 x 17 = 10,653,696 bytes.
  ASSERT_TRUE(YHDCGeometryForSize(Y_HDC_GEOMETRY_10MB_IMAGE_SIZE, &geom));
  EXPECT_EQ(geom.num_cylinders, 306);
  EXPECT_EQ(geom.num_heads, 4);
  EXPECT_EQ(geom.num_sectors_per_track, 17);
  EXPECT_EQ(YHDCGeometryImageSize(&geom), Y_HDC_GEOMETRY_10MB_IMAGE_SIZE);
  EXPECT_EQ(YHDCGeometryCylinderSize(&geom), 4u * 17u * 512u);

  // 10 MiB (10 * 1024 * 1024 = 10,485,760 bytes) rounds down to 301 x 4 x 17.
  ASSERT_TRUE(YHDCGeometryForSize(10u * 1024u * 1024u, &geom));
  EXPECT_EQ(geom.num_cylinders, 301);
  EXPECT_EQ(geom.num_heads, 4);
  EXPECT_EQ(geom.num_sectors_per_track, 17);
  EXPECT_EQ(YHDCGeometryImageSize(&geom), 10479616u);

  // 20MB: 615 x 4 x 17 = 21,411,840 bytes.
  ASSERT_TRUE(YHDCGeometryForSize(615u * 4u * 17u * 512u, &geom));
  EXPECT_EQ(geom.num_cylinders, 615);
  EXPECT_EQ(geom.num_heads, 4);
  EXPECT_EQ(geom.num_sectors_per_track, 17);

  // 40MB ST-251 byte length (820 x 6 x 17 = 42,823,680) computes 984 x 5 x 17.
  ASSERT_TRUE(YHDCGeometryForSize(820u * 6u * 17u * 512u, &geom));
  EXPECT_EQ(geom.num_cylinders, 984);
  EXPECT_EQ(geom.num_heads, 5);
  EXPECT_EQ(geom.num_sectors_per_track, 17);

  // 80MB: 1024 x 9 x 17 = 80,216,064 bytes.
  ASSERT_TRUE(YHDCGeometryForSize(1024u * 9u * 17u * 512u, &geom));
  EXPECT_EQ(geom.num_cylinders, 1024);
  EXPECT_EQ(geom.num_heads, 9);
  EXPECT_EQ(geom.num_sectors_per_track, 17);

  // 136MB boundary: 1024 x 16 x 17 = 278,528 sectors stays at 17 spt;
  // one sector above switches to 63 spt.
  ASSERT_TRUE(YHDCGeometryForSize(1024u * 16u * 17u * 512u, &geom));
  EXPECT_EQ(geom.num_cylinders, 1024);
  EXPECT_EQ(geom.num_heads, 16);
  EXPECT_EQ(geom.num_sectors_per_track, 17);

  ASSERT_TRUE(YHDCGeometryForSize((1024u * 16u * 17u + 1u) * 512u, &geom));
  EXPECT_EQ(geom.num_sectors_per_track, 63);
  EXPECT_EQ(geom.num_heads, 5);
  EXPECT_EQ(geom.num_cylinders, (1024u * 16u * 17u + 1u) / (5u * 63u));

  // Maximum 504MB: 1024 x 16 x 63 = 528,482,304 bytes.
  ASSERT_TRUE(YHDCGeometryForSize(Y_HDC_MAX_IMAGE_SIZE, &geom));
  EXPECT_EQ(geom.num_cylinders, 1024);
  EXPECT_EQ(geom.num_heads, 16);
  EXPECT_EQ(geom.num_sectors_per_track, 63);
  EXPECT_EQ(YHDCGeometryImageSize(&geom), Y_HDC_MAX_IMAGE_SIZE);
  EXPECT_EQ(YHDCGeometryCylinderSize(&geom), 16u * 63u * 512u);
}

TEST(HDCGeometryTest, ReadsValidFdiskPartitionTable) {
  // An ST-251 40MB image (820 x 6 x 17) partitioned elsewhere preserves its
  // 6-head geometry from the partition table rather than the computed 984x5x17.
  const YHDCDriveGeometry kST251 = {820, 6, 17};
  const uint32_t kSize = YHDCGeometryImageSize(&kST251);
  uint8_t mbr[Y_HDC_SECTOR_SIZE] = {};
  // Primary FAT16 partition (cylinders 0..499) and extended partition
  // (500..819).
  WriteFdiskPartition(mbr, 0, 0x04, kST251, 0, 1, 1, 499);
  WriteFdiskPartition(mbr, 1, 0x05, kST251, 500, 0, 1, 819);

  YHDCDriveGeometry geom = {};
  ASSERT_TRUE(YHDCGeometryFromPartitionTable(mbr, kSize, &geom));
  EXPECT_EQ(geom.num_cylinders, 820);
  EXPECT_EQ(geom.num_heads, 6);
  EXPECT_EQ(geom.num_sectors_per_track, 17);

  ASSERT_TRUE(YHDCGeometryFromImage(mbr, kSize, &geom));
  EXPECT_EQ(geom.num_cylinders, 820);
  EXPECT_EQ(geom.num_heads, 6);
  EXPECT_EQ(geom.num_sectors_per_track, 17);
}

TEST(HDCGeometryTest, RejectsInvalidPartitionTablesAndFallsBack) {
  const YHDCDriveGeometry kST251 = {820, 6, 17};
  const uint32_t kSize = YHDCGeometryImageSize(&kST251);
  YHDCDriveGeometry computed = {};
  ASSERT_TRUE(YHDCGeometryForSize(kSize, &computed));

  // 1. Blank sector (no 55 AA signature).
  {
    uint8_t mbr[Y_HDC_SECTOR_SIZE] = {};
    YHDCDriveGeometry geom = {};
    EXPECT_FALSE(YHDCGeometryFromPartitionTable(mbr, kSize, &geom));
    ASSERT_TRUE(YHDCGeometryFromImage(mbr, kSize, &geom));
    EXPECT_EQ(geom.num_cylinders, computed.num_cylinders);
    EXPECT_EQ(geom.num_heads, computed.num_heads);
    EXPECT_EQ(geom.num_sectors_per_track, computed.num_sectors_per_track);
  }

  // 2. Signature present but all four partition slots empty.
  {
    uint8_t mbr[Y_HDC_SECTOR_SIZE] = {};
    mbr[510] = 0x55;
    mbr[511] = 0xAA;
    YHDCDriveGeometry geom = {};
    EXPECT_FALSE(YHDCGeometryFromPartitionTable(mbr, kSize, &geom));
    ASSERT_TRUE(YHDCGeometryFromImage(mbr, kSize, &geom));
    EXPECT_EQ(geom.num_heads, computed.num_heads);
  }

  // 3. Inconsistent CHS and LBA (LBA shifted by 1).
  {
    uint8_t mbr[Y_HDC_SECTOR_SIZE] = {};
    WriteFdiskPartition(mbr, 0, 0x06, kST251, 0, 1, 1, 819);
    // Corrupt start LBA.
    WriteLE32(&mbr[446 + 8], 18);
    YHDCDriveGeometry geom = {};
    EXPECT_FALSE(YHDCGeometryFromPartitionTable(mbr, kSize, &geom));
    ASSERT_TRUE(YHDCGeometryFromImage(mbr, kSize, &geom));
    EXPECT_EQ(geom.num_heads, computed.num_heads);
  }

  // 4. 255 heads (BIOS-translated geometry the controller cannot report).
  {
    uint8_t mbr[Y_HDC_SECTOR_SIZE] = {};
    mbr[510] = 0x55;
    mbr[511] = 0xAA;
    uint8_t* entry = &mbr[446];
    entry[0] = 0x80;
    WriteCHS(&entry[1], 0, 1, 1);
    entry[4] = 0x06;
    WriteCHS(&entry[5], 4, 254, 63);
    WriteLE32(&entry[8], 63);
    WriteLE32(&entry[12], 5u * 255u * 63u - 63u);
    YHDCDriveGeometry geom = {};
    EXPECT_FALSE(YHDCGeometryFromPartitionTable(mbr, kSize, &geom));
    ASSERT_TRUE(YHDCGeometryFromImage(mbr, kSize, &geom));
    EXPECT_EQ(geom.num_heads, computed.num_heads);
  }

  // 5. Partition extending past the end of the image.
  {
    const YHDCDriveGeometry kTooBig = {821, 6, 17};
    uint8_t mbr[Y_HDC_SECTOR_SIZE] = {};
    WriteFdiskPartition(mbr, 0, 0x06, kTooBig, 0, 1, 1, 820);
    YHDCDriveGeometry geom = {};
    EXPECT_FALSE(YHDCGeometryFromPartitionTable(mbr, kSize, &geom));
    ASSERT_TRUE(YHDCGeometryFromImage(mbr, kSize, &geom));
    EXPECT_EQ(geom.num_heads, computed.num_heads);
  }
}

TEST(HDCGeometryTest, ClampsPartitionTableCylindersToMax) {
  // Extending a 20MB (615 x 4 x 17) image to 40MB gives 1,230 cylinders under
  // 4 x 17; keeping the table's heads and sectors and clamping cylinders to
  // 1024 preserves access to the existing partition.
  const YHDCDriveGeometry k20MB = {615, 4, 17};
  const uint32_t k40MBSize = 820u * 6u * 17u * 512u;
  uint8_t mbr[Y_HDC_SECTOR_SIZE] = {};
  WriteFdiskPartition(mbr, 0, 0x06, k20MB, 0, 1, 1, 614);

  YHDCDriveGeometry geom = {};
  ASSERT_TRUE(YHDCGeometryFromPartitionTable(mbr, k40MBSize, &geom));
  EXPECT_EQ(geom.num_cylinders, Y_HDC_MAX_IMAGE_CYLINDERS);
  EXPECT_EQ(geom.num_heads, 4);
  EXPECT_EQ(geom.num_sectors_per_track, 17);

  ASSERT_TRUE(YHDCGeometryFromImage(mbr, k40MBSize, &geom));
  EXPECT_EQ(geom.num_cylinders, Y_HDC_MAX_IMAGE_CYLINDERS);
  EXPECT_EQ(geom.num_heads, 4);
  EXPECT_EQ(geom.num_sectors_per_track, 17);
}

TEST(HDCGeometryTest, ComputedAndPartitionTableRulesAgree) {
  // For a broad spread of sizes across the entire valid range (including exact
  // period sizes, odd MB sizes, partial cylinders, and the 17->63 spt
  // transition), partitioning under the computed geometry and reading the table
  // back must recover the exact same geometry.
  const uint32_t kTestSizes[] = {
      Y_HDC_MIN_IMAGE_SIZE,
      2u * 1024u * 1024u,
      5u * 1024u * 1024u + 512u,
      10u * 1024u * 1024u,
      Y_HDC_GEOMETRY_10MB_IMAGE_SIZE,
      20u * 1024u * 1024u,
      615u * 4u * 17u * 512u,
      33u * 1024u * 1024u,
      40u * 1024u * 1024u,
      820u * 6u * 17u * 512u,
      80u * 1024u * 1024u,
      1024u * 9u * 17u * 512u,
      1024u * 16u * 17u * 512u,
      (1024u * 16u * 17u + 1u) * 512u,
      200u * 1024u * 1024u,
      350u * 1024u * 1024u + 1536u,
      Y_HDC_MAX_IMAGE_SIZE,
  };

  for (uint32_t size : kTestSizes) {
    YHDCDriveGeometry computed = {};
    ASSERT_TRUE(YHDCGeometryForSize(size, &computed)) << "size=" << size;
    EXPECT_GE(computed.num_cylinders, 1u);
    EXPECT_LE(computed.num_cylinders, Y_HDC_MAX_IMAGE_CYLINDERS);
    EXPECT_GE(computed.num_heads, 4u);
    EXPECT_LE(computed.num_heads, Y_HDC_MAX_HEADS);
    EXPECT_LE(YHDCGeometryImageSize(&computed), size);

    uint8_t mbr[Y_HDC_SECTOR_SIZE] = {};
    WriteFdiskPartition(
        mbr, 0, 0x06, computed, 0, 1, 1,
        static_cast<uint16_t>(computed.num_cylinders - 1));

    YHDCDriveGeometry from_table = {};
    ASSERT_TRUE(YHDCGeometryFromPartitionTable(mbr, size, &from_table))
        << "size=" << size;
    EXPECT_EQ(from_table.num_cylinders, computed.num_cylinders)
        << "size=" << size;
    EXPECT_EQ(from_table.num_heads, computed.num_heads) << "size=" << size;
    EXPECT_EQ(from_table.num_sectors_per_track, computed.num_sectors_per_track)
        << "size=" << size;

    YHDCDriveGeometry from_image = {};
    ASSERT_TRUE(YHDCGeometryFromImage(mbr, size, &from_image))
        << "size=" << size;
    EXPECT_EQ(from_image.num_cylinders, computed.num_cylinders);
    EXPECT_EQ(from_image.num_heads, computed.num_heads);
    EXPECT_EQ(from_image.num_sectors_per_track, computed.num_sectors_per_track);
  }
}

}  // namespace
