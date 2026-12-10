// A FatFs-backed disk image file on an already-mounted volume, which a drive
// reads and writes a byte at a time (or whole sectors for USB mass storage).
//
// What the guest writes goes to the volume a sector at a time, as soon as the
// last byte of the sector is in, so nothing written waits in memory to be lost
// when power goes.
#ifndef YAX86_SHARED_DISK_DISK_IMAGE_H
#define YAX86_SHARED_DISK_DISK_IMAGE_H

#include <stdbool.h>
#include <stdint.h>

#include "ff.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// Whether an image is open, and if not, why.
typedef enum DiskImageStatus {
  kDiskImageOpen = 0,
  kDiskImageNoCard,
  kDiskImageCardNotAnswering,
  kDiskImageNoFilesystem,
  kDiskImageNotFound,
  kDiskImageWrongSize,
  kDiskImageIncompatibleDrive,
  // Closed with DiskImageClose(): a drive with no disk in it.
  kDiskImageEjected,
} DiskImageStatus;

// What reading and writing an image has cost, for the report.
typedef struct DiskImageStats {
  // Sectors read from and written to the card, reads and writes that failed,
  // and the time they took, which the VM waits for.
  uint32_t num_sector_reads;
  uint32_t num_sector_writes;
  uint32_t num_errors;
  uint64_t read_us;
  uint64_t write_us;
} DiskImageStats;

// Monotonic microsecond clock passed in by the host for read_us and write_us,
// or NULL when timing is not needed.
typedef uint64_t (*DiskImageClock)(void);

enum {
  // Sector size of disk images and FAT media, in bytes.
  kDiskImageSectorSize = 512,
  // The size of an image's map of where its clusters are on the card: two
  // entries for each run of clusters that follow each other, and two more.
  // 64 covers an image in up to 31 pieces, and a file copied onto a card is
  // usually in one.
  kDiskImageNumLinkMapEntries = 64,
  // The longest name DiskImageName() gives: an 8.3 name, which is all the
  // card's file system keeps.
  kDiskImageNameLength = 12,
};

typedef struct DiskImage {
  DiskImageStatus status;
  // Where the image is on the card, whether or not it opened. The caller's
  // string, which must outlive the image.
  const char* path;
  // Whether seeking looks the sector up in link_map. Without it, FatFs walks
  // the cluster chain from the start of the file to seek backwards, which an
  // image that is too fragmented for the map falls back to.
  bool uses_fast_seek;
  DiskImageStats stats;

  FIL file;
  uint32_t size;
  DWORD link_map[kDiskImageNumLinkMapEntries];

  // The one sector of the image held in memory. A drive moves a sector a byte
  // at a time, in order, so one is enough to read or write each from the card
  // once.
  uint8_t sector[kDiskImageSectorSize];
  int32_t sector_index;
  bool is_sector_dirty;
  DiskImageClock now_us;
} DiskImage;

// Returns whether an image file of size bytes is accepted by the caller.
typedef bool (*DiskImageAcceptSize)(uint32_t size, void* context);

// Open the image at path on a mounted FatFs volume if accept_size accepts its
// byte length, and return whether it opened. The result is also kept in
// image->status, and its byte length in image->size.
DiskImageStatus DiskImageOpenWithFilter(
    DiskImage* image, const char* path, DiskImageAcceptSize accept_size,
    void* context, DiskImageClock now_us);

// Open the image at path on a mounted FatFs volume, which must be one of
// sizes[0..num_sizes) bytes long, and return whether it opened. The result is
// also kept in image->status, and its byte length in image->size.
DiskImageStatus DiskImageOpenSizes(
    DiskImage* image, const char* path, const uint32_t* sizes,
    uint8_t num_sizes, DiskImageClock now_us);

// Open the image at path on a mounted FatFs volume, which must be exactly size
// bytes, and return whether it opened. The result is also kept in
// image->status.
DiskImageStatus DiskImageOpen(
    DiskImage* image, const char* path, uint32_t size, DiskImageClock now_us);

// A few words on why an image did not open, for the status page and reports.
const char* DiskImageDescribeStatus(DiskImageStatus status);

// Close an image, writing back the sector the guest was part way through
// writing, if any, and leave it ejected.
void DiskImageClose(DiskImage* image);

// An image's file name, without its folders, in capitals, as DOS shows a
// name. A name too long for kDiskImageNameLength keeps its first characters
// and ends in ~, as DOS shortens a long name.
void DiskImageName(const char* path, char name[kDiskImageNameLength + 1]);

// Read or write a byte of an open image. A read from beyond the image, or
// from a sector that could not be read, returns 0xFF; a write beyond it is
// dropped.
uint8_t DiskImageReadByte(DiskImage* image, uint32_t offset);
void DiskImageWriteByte(DiskImage* image, uint32_t offset, uint8_t value);

// Read or write num_sectors whole sectors of an open image from the one at
// index, all of which must be in it, and return whether the card took them. A
// run goes to the card in as few accesses as its clusters allow - for a
// computer over USB, rather than a drive's byte at a time. The sector held for
// the bytes is written back first, and is read again after a write.
bool DiskImageReadSectors(
    DiskImage* image, uint32_t index, uint8_t* data, uint32_t num_sectors);
bool DiskImageWriteSectors(
    DiskImage* image, uint32_t index, const uint8_t* data,
    uint32_t num_sectors);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_DISK_DISK_IMAGE_H
