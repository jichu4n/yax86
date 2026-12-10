#include <stddef.h>

#ifndef YAX86_HDC_BUNDLE_H
#include "public.h"
#endif  // YAX86_HDC_BUNDLE_H

enum {
  Y_HDC_MBR_SIGNATURE_OFFSET = 510,
  Y_HDC_MBR_SIGNATURE_0 = 0x55,
  Y_HDC_MBR_SIGNATURE_1 = 0xAA,
  Y_HDC_MBR_PARTITION_TABLE_OFFSET = 446,
  Y_HDC_MBR_PARTITION_ENTRY_SIZE = 16,
  Y_HDC_MBR_NUM_PARTITIONS = 4,
  Y_HDC_COMPUTED_MIN_HEADS = 4,
};

Y_FILE_PRIVATE uint32_t YHDCReadLE32(const uint8_t* bytes) {
  return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
         ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

Y_FILE_PRIVATE uint16_t
YHDCDecodeCHSCylinder(uint8_t sector_cyl_byte, uint8_t cyl_low) {
  return (uint16_t)(((uint16_t)(sector_cyl_byte & 0xC0) << 2) | cyl_low);
}

Y_FILE_PRIVATE uint8_t YHDCDecodeCHSSector(uint8_t sector_cyl_byte) {
  return (uint8_t)(sector_cyl_byte & 0x3F);
}

Y_PUBLIC bool YHDCGeometryForSize(
    uint32_t image_size, YHDCDriveGeometry* geometry) {
  if (geometry == NULL || !YHDCIsValidImageSize(image_size)) {
    return false;
  }
  const uint32_t num_sectors = image_size / Y_HDC_SECTOR_SIZE;
  static const uint8_t kSectorsPerTrackOptions[] = {17, 63};
  for (size_t i = 0;
       i < sizeof(kSectorsPerTrackOptions) / sizeof(kSectorsPerTrackOptions[0]);
       ++i) {
    const uint8_t spt = kSectorsPerTrackOptions[i];
    for (uint8_t heads = Y_HDC_COMPUTED_MIN_HEADS; heads <= Y_HDC_MAX_HEADS;
         ++heads) {
      const uint32_t sectors_per_cylinder = (uint32_t)heads * spt;
      if (num_sectors <=
          (uint32_t)Y_HDC_MAX_IMAGE_CYLINDERS * sectors_per_cylinder) {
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

Y_PUBLIC bool YHDCGeometryFromPartitionTable(
    const uint8_t first_sector[Y_HDC_SECTOR_SIZE], uint32_t image_size,
    YHDCDriveGeometry* geometry) {
  if (first_sector == NULL || geometry == NULL ||
      !YHDCIsValidImageSize(image_size)) {
    return false;
  }
  if (first_sector[Y_HDC_MBR_SIGNATURE_OFFSET] != Y_HDC_MBR_SIGNATURE_0 ||
      first_sector[Y_HDC_MBR_SIGNATURE_OFFSET + 1] != Y_HDC_MBR_SIGNATURE_1) {
    return false;
  }

  uint8_t num_heads = 0;
  uint8_t num_sectors_per_track = 0;
  uint8_t num_partitions = 0;
  for (uint8_t i = 0; i < Y_HDC_MBR_NUM_PARTITIONS; ++i) {
    const uint8_t* entry = &first_sector
                               [Y_HDC_MBR_PARTITION_TABLE_OFFSET +
                                i * Y_HDC_MBR_PARTITION_ENTRY_SIZE];
    const uint8_t type = entry[4];
    const uint32_t start_lba = YHDCReadLE32(&entry[8]);
    const uint32_t num_sectors = YHDCReadLE32(&entry[12]);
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
    const uint8_t end_sector = YHDCDecodeCHSSector(entry[6]);
    if (end_head >= Y_HDC_MAX_HEADS || end_sector == 0) {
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
  if (num_cylinders > Y_HDC_MAX_IMAGE_CYLINDERS) {
    num_cylinders = Y_HDC_MAX_IMAGE_CYLINDERS;
  }
  const uint32_t total_geometry_sectors = num_cylinders * sectors_per_cylinder;

  for (uint8_t i = 0; i < Y_HDC_MBR_NUM_PARTITIONS; ++i) {
    const uint8_t* entry = &first_sector
                               [Y_HDC_MBR_PARTITION_TABLE_OFFSET +
                                i * Y_HDC_MBR_PARTITION_ENTRY_SIZE];
    if (entry[4] == 0) {
      continue;
    }
    const uint8_t start_head = entry[1];
    const uint8_t start_sector = YHDCDecodeCHSSector(entry[2]);
    const uint16_t start_cyl = YHDCDecodeCHSCylinder(entry[2], entry[3]);
    const uint8_t end_head = entry[5];
    const uint8_t end_sector = YHDCDecodeCHSSector(entry[6]);
    const uint16_t end_cyl = YHDCDecodeCHSCylinder(entry[6], entry[7]);
    const uint32_t start_lba = YHDCReadLE32(&entry[8]);
    const uint32_t num_sectors = YHDCReadLE32(&entry[12]);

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

Y_PUBLIC bool YHDCGeometryFromImage(
    const uint8_t first_sector[Y_HDC_SECTOR_SIZE], uint32_t image_size,
    YHDCDriveGeometry* geometry) {
  if (geometry == NULL || !YHDCIsValidImageSize(image_size)) {
    return false;
  }
  if (first_sector != NULL &&
      YHDCGeometryFromPartitionTable(first_sector, image_size, geometry)) {
    return true;
  }
  return YHDCGeometryForSize(image_size, geometry);
}
