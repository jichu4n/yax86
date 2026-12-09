// Hard disk image size limits and geometry selection. Pure logic with no I/O,
// shared by SDL and the SD card hosts.
//
// An image must be a whole number of 512-byte sectors, strictly larger than the
// largest floppy image (Y_FDC_MAX_IMAGE_SIZE, 1.44MB), and at most 1024 x 16 x
// 63 sectors (528,482,304 bytes, 504MB), where the XTIDE Universal BIOS uses
// the drive's geometry without translation.
//
// Geometry is read from a self-consistent MBR partition table in sector 0 when
// present, and otherwise computed from the image's byte length.
#ifndef YAX86_SHARED_DISK_HARD_DISK_GEOMETRY_H
#define YAX86_SHARED_DISK_HARD_DISK_GEOMETRY_H

#include <stdbool.h>
#include <stdint.h>

#include "core/fdc.h"
#include "core/hdc.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  // Smallest accepted hard disk image size in bytes: one sector larger than
  // the largest floppy format, so floppy and hard disk images stay disjoint.
  kHardDiskMinImageSize = Y_FDC_MAX_IMAGE_SIZE + Y_HDC_SECTOR_SIZE,
  // Maximum cylinders without BIOS geometry translation.
  kHardDiskMaxCylinders = 1024,
  // Maximum heads and sectors per track from the ATA controller.
  kHardDiskMaxHeads = Y_HDC_MAX_HEADS,
  kHardDiskMaxSectorsPerTrack = Y_HDC_MAX_SECTORS_PER_TRACK,
  // Maximum accepted capacity in sectors and bytes (1024 x 16 x 63 = 504MB).
  kHardDiskMaxSectors = kHardDiskMaxCylinders * kHardDiskMaxHeads *
      kHardDiskMaxSectorsPerTrack,
  kHardDiskMaxImageSize = kHardDiskMaxSectors * Y_HDC_SECTOR_SIZE,
  // Megabyte unit and target bounds for creating a new blank hard disk image.
  kHardDiskBytesPerMB = 1024 * 1024,
  kHardDiskMinBlankMB = 2,
  kHardDiskMaxBlankMB = 504,
  kHardDiskDefaultBlankMB = 20,
};

// Returns whether image_size is within the accepted hard disk image limits and
// a whole number of 512-byte sectors.
bool HardDiskGeometryIsValidImageSize(uint32_t image_size);

// Returns the byte length of an image with the given geometry, or 0 if
// geometry is NULL.
uint32_t HardDiskGeometryImageSize(const YHDCDriveGeometry* geometry);

// Returns the byte length of one cylinder of geometry, or 0 if geometry is
// NULL.
uint32_t HardDiskGeometryCylinderSize(const YHDCDriveGeometry* geometry);

// Returns the cylinder-rounded byte length of a new blank hard disk image for
// a target size in megabytes (1MB = 1,048,576 bytes) in [kHardDiskMinBlankMB,
// kHardDiskMaxBlankMB], or 0 if out of range.
uint32_t HardDiskGeometryBlankSizeForMB(uint16_t megabytes);

// Returns image_size rounded to the nearest megabyte (1MB = 1,048,576 bytes).
uint16_t HardDiskGeometryMegabytes(uint32_t image_size);

// Computes a geometry for an image of image_size bytes: 17 sectors per track
// with the fewest heads from 4 to 16 that keep cylinders at most 1024, or 63
// sectors per track the same way above 278,528 sectors. Cylinders are rounded
// down. Returns false if image_size is outside the accepted limits.
bool HardDiskGeometryForSize(uint32_t image_size, YHDCDriveGeometry* geometry);

// Infers a geometry from the MBR partition table in first_sector for an image
// of image_size bytes. Accepts the table only when sector 0 ends in 55 AA, has
// at least one non-empty partition entry, yields 1 to 16 heads, 1 to 63
// sectors per track and at least 1 cylinder (clamped to 1024 so BIOS
// translation is not needed), and every non-empty entry's start and end CHS
// match its start LBA and end LBA inside that geometry.
bool HardDiskGeometryFromPartitionTable(
    const uint8_t first_sector[Y_HDC_SECTOR_SIZE], uint32_t image_size,
    YHDCDriveGeometry* geometry);

// Chooses a geometry for an image given its first sector (or NULL to skip
// partition table inspection) and byte size: from the partition table if it is
// valid and self-consistent, otherwise from HardDiskGeometryForSize(). Returns
// false only if image_size is outside the accepted limits or geometry is NULL.
bool HardDiskGeometryFromImage(
    const uint8_t first_sector[Y_HDC_SECTOR_SIZE], uint32_t image_size,
    YHDCDriveGeometry* geometry);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_DISK_HARD_DISK_GEOMETRY_H
