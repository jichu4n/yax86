#include "shared/disk/hard_disk_geometry.h"

#include <stddef.h>

enum {
  kMBRSignatureOffset = 510,
  kMBRSignature0 = 0x55,
  kMBRSignature1 = 0xAA,
  kMBRPartitionTableOffset = 446,
  kMBRPartitionEntrySize = 16,
  kMBRNumPartitions = 4,
  kComputedMinHeads = 4,
};

static uint32_t ReadLE32(const uint8_t* bytes) {
  return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
         ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static uint16_t DecodeCHSCylinder(uint8_t sector_cyl_byte, uint8_t cyl_low) {
  return (uint16_t)(((uint16_t)(sector_cyl_byte & 0xC0) << 2) | cyl_low);
}

static uint8_t DecodeCHSSector(uint8_t sector_cyl_byte) {
  return (uint8_t)(sector_cyl_byte & 0x3F);
}

bool HardDiskGeometryIsValidImageSize(uint32_t image_size) {
  return image_size >= kHardDiskMinImageSize &&
         image_size <= kHardDiskMaxImageSize &&
         (image_size % Y_HDC_SECTOR_SIZE) == 0;
}

uint32_t HardDiskGeometryImageSize(const YHDCDriveGeometry* geometry) {
  if (geometry == NULL) {
    return 0;
  }
  return (uint32_t)geometry->num_cylinders * (uint32_t)geometry->num_heads *
         (uint32_t)geometry->num_sectors_per_track * Y_HDC_SECTOR_SIZE;
}

uint32_t HardDiskGeometryCylinderSize(const YHDCDriveGeometry* geometry) {
  if (geometry == NULL) {
    return 0;
  }
  return (uint32_t)geometry->num_heads *
         (uint32_t)geometry->num_sectors_per_track * Y_HDC_SECTOR_SIZE;
}

uint32_t HardDiskGeometryBlankSizeForMB(uint16_t megabytes) {
  if (megabytes < kHardDiskMinBlankMB || megabytes > kHardDiskMaxBlankMB) {
    return 0;
  }
  YHDCDriveGeometry geometry;
  if (!HardDiskGeometryForSize(
          (uint32_t)megabytes * (uint32_t)kHardDiskBytesPerMB, &geometry)) {
    return 0;
  }
  return HardDiskGeometryImageSize(&geometry);
}

uint16_t HardDiskGeometryMegabytes(uint32_t image_size) {
  return (uint16_t)(((uint64_t)image_size + (uint64_t)kHardDiskBytesPerMB / 2) /
                    (uint64_t)kHardDiskBytesPerMB);
}

bool HardDiskGeometryForSize(uint32_t image_size, YHDCDriveGeometry* geometry) {
  if (geometry == NULL || !HardDiskGeometryIsValidImageSize(image_size)) {
    return false;
  }
  const uint32_t num_sectors = image_size / Y_HDC_SECTOR_SIZE;
  static const uint8_t kSectorsPerTrackOptions[] = {17, 63};
  for (size_t i = 0;
       i < sizeof(kSectorsPerTrackOptions) / sizeof(kSectorsPerTrackOptions[0]);
       ++i) {
    const uint8_t spt = kSectorsPerTrackOptions[i];
    for (uint8_t heads = kComputedMinHeads; heads <= kHardDiskMaxHeads;
         ++heads) {
      const uint32_t sectors_per_cylinder = (uint32_t)heads * spt;
      if (num_sectors <=
          (uint32_t)kHardDiskMaxCylinders * sectors_per_cylinder) {
        geometry->num_cylinders =
            (uint16_t)(num_sectors / sectors_per_cylinder);
        geometry->num_heads = heads;
        geometry->num_sectors_per_track = spt;
        return true;
      }
    }
  }
  return false;
}

bool HardDiskGeometryFromPartitionTable(
    const uint8_t first_sector[Y_HDC_SECTOR_SIZE], uint32_t image_size,
    YHDCDriveGeometry* geometry) {
  if (first_sector == NULL || geometry == NULL ||
      !HardDiskGeometryIsValidImageSize(image_size)) {
    return false;
  }
  if (first_sector[kMBRSignatureOffset] != kMBRSignature0 ||
      first_sector[kMBRSignatureOffset + 1] != kMBRSignature1) {
    return false;
  }

  uint8_t num_heads = 0;
  uint8_t num_sectors_per_track = 0;
  uint8_t num_partitions = 0;
  for (uint8_t i = 0; i < kMBRNumPartitions; ++i) {
    const uint8_t* entry =
        &first_sector[kMBRPartitionTableOffset + i * kMBRPartitionEntrySize];
    const uint8_t type = entry[4];
    const uint32_t start_lba = ReadLE32(&entry[8]);
    const uint32_t num_sectors = ReadLE32(&entry[12]);
    if (type == 0) {
      if (start_lba != 0 || num_sectors != 0) {
        return false;
      }
      continue;
    }
    if (start_lba == 0 || num_sectors == 0) {
      return false;
    }
    const uint8_t end_head = entry[5];
    const uint8_t end_sector = DecodeCHSSector(entry[6]);
    if (end_head >= kHardDiskMaxHeads || end_sector == 0) {
      return false;
    }
    if (end_head + 1 > num_heads) {
      num_heads = (uint8_t)(end_head + 1);
    }
    if (end_sector > num_sectors_per_track) {
      num_sectors_per_track = end_sector;
    }
    ++num_partitions;
  }

  if (num_partitions == 0) {
    return false;
  }

  const uint32_t image_sectors = image_size / Y_HDC_SECTOR_SIZE;
  const uint32_t sectors_per_cylinder =
      (uint32_t)num_heads * num_sectors_per_track;
  uint32_t num_cylinders = image_sectors / sectors_per_cylinder;
  if (num_cylinders == 0) {
    return false;
  }
  if (num_cylinders > kHardDiskMaxCylinders) {
    num_cylinders = kHardDiskMaxCylinders;
  }
  const uint32_t total_geometry_sectors = num_cylinders * sectors_per_cylinder;

  for (uint8_t i = 0; i < kMBRNumPartitions; ++i) {
    const uint8_t* entry =
        &first_sector[kMBRPartitionTableOffset + i * kMBRPartitionEntrySize];
    if (entry[4] == 0) {
      continue;
    }
    const uint8_t start_head = entry[1];
    const uint8_t start_sector = DecodeCHSSector(entry[2]);
    const uint16_t start_cyl = DecodeCHSCylinder(entry[2], entry[3]);
    const uint8_t end_head = entry[5];
    const uint8_t end_sector = DecodeCHSSector(entry[6]);
    const uint16_t end_cyl = DecodeCHSCylinder(entry[6], entry[7]);
    const uint32_t start_lba = ReadLE32(&entry[8]);
    const uint32_t num_sectors = ReadLE32(&entry[12]);

    if (start_lba >= total_geometry_sectors ||
        num_sectors > total_geometry_sectors - start_lba) {
      return false;
    }
    if (start_sector == 0 || start_sector > num_sectors_per_track ||
        start_head >= num_heads || start_cyl >= num_cylinders ||
        end_sector == 0 || end_sector > num_sectors_per_track ||
        end_head >= num_heads || end_cyl >= num_cylinders) {
      return false;
    }
    const uint32_t chs_start_lba =
        ((uint32_t)start_cyl * num_heads + start_head) * num_sectors_per_track +
        (start_sector - 1);
    const uint32_t chs_end_lba =
        ((uint32_t)end_cyl * num_heads + end_head) * num_sectors_per_track +
        (end_sector - 1);
    const uint32_t expected_end_lba = start_lba + num_sectors - 1;
    if (chs_start_lba != start_lba || chs_end_lba != expected_end_lba) {
      return false;
    }
  }

  geometry->num_cylinders = (uint16_t)num_cylinders;
  geometry->num_heads = num_heads;
  geometry->num_sectors_per_track = num_sectors_per_track;
  return true;
}

bool HardDiskGeometryFromImage(
    const uint8_t first_sector[Y_HDC_SECTOR_SIZE], uint32_t image_size,
    YHDCDriveGeometry* geometry) {
  if (geometry == NULL || !HardDiskGeometryIsValidImageSize(image_size)) {
    return false;
  }
  if (first_sector != NULL &&
      HardDiskGeometryFromPartitionTable(first_sector, image_size, geometry)) {
    return true;
  }
  return HardDiskGeometryForSize(image_size, geometry);
}
