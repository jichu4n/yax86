#include "shared/disk/disk_image.h"

#include <ctype.h>
#include <string.h>

enum {
  kSectorSize = kDiskImageSectorSize,
  kNoSector = -1,
  // What a read from beyond the image, or one that failed, returns: what an
  // undriven data bus reads.
  kOpenBusByte = 0xFF,
};

static const char* const kStatusDescriptions[] = {
    [kDiskImageOpen] = "open",
    [kDiskImageNoCard] = "no SD card",
    [kDiskImageCardNotAnswering] = "SD card did not answer",
    [kDiskImageNoFilesystem] = "no FAT volume",
    [kDiskImageNotFound] = "no image",
    [kDiskImageWrongSize] = "image is the wrong size",
    [kDiskImageIncompatibleDrive] = "wrong disk type for drive",
    [kDiskImageEjected] = "ejected",
};

static uint64_t NowUs(const DiskImage* image) {
  return image->now_us != NULL ? image->now_us() : 0;
}

// Have FatFs map where the image's clusters are, so that a seek is a lookup.
static bool MapClusters(DiskImage* image) {
  image->link_map[0] = kDiskImageNumLinkMapEntries;
  image->file.cltbl = image->link_map;
  if (f_lseek(&image->file, CREATE_LINKMAP) == FR_OK) {
    return true;
  }
  image->file.cltbl = NULL;
  return false;
}

static DiskImageStatus Open(
    DiskImage* image, const char* path, DiskImageAcceptSize accept_size,
    void* context) {
  const FRESULT result = f_open(&image->file, path, FA_READ | FA_WRITE);
  if (result == FR_NOT_READY || result == FR_DISK_ERR) {
    return kDiskImageCardNotAnswering;
  }
  if (result == FR_NO_FILESYSTEM || result == FR_NOT_ENABLED) {
    return kDiskImageNoFilesystem;
  }
  if (result != FR_OK) {
    return kDiskImageNotFound;
  }
  const FSIZE_t file_size = f_size(&image->file);
  if (accept_size == NULL || !accept_size((uint32_t)file_size, context)) {
    f_close(&image->file);
    return kDiskImageWrongSize;
  }
  image->size = (uint32_t)file_size;
  image->sector_index = kNoSector;
  image->uses_fast_seek = MapClusters(image);
  return kDiskImageOpen;
}

typedef struct ExactSizesFilter {
  const uint32_t* sizes;
  uint8_t num_sizes;
} ExactSizesFilter;

static bool AcceptExactSize(uint32_t size, void* context) {
  const ExactSizesFilter* filter = context;
  for (uint8_t i = 0; i < filter->num_sizes; ++i) {
    if (size == filter->sizes[i]) {
      return true;
    }
  }
  return false;
}

DiskImageStatus DiskImageOpenWithFilter(
    DiskImage* image, const char* path, DiskImageAcceptSize accept_size,
    void* context, DiskImageClock now_us) {
  image->path = path;
  image->now_us = now_us;
  image->uses_fast_seek = false;
  image->is_sector_dirty = false;
  image->size = 0;
  image->sector_index = kNoSector;
  image->status = Open(image, path, accept_size, context);
  return image->status;
}

DiskImageStatus DiskImageOpenSizes(
    DiskImage* image, const char* path, const uint32_t* sizes,
    uint8_t num_sizes, DiskImageClock now_us) {
  ExactSizesFilter filter = {.sizes = sizes, .num_sizes = num_sizes};
  return DiskImageOpenWithFilter(image, path, AcceptExactSize, &filter, now_us);
}

DiskImageStatus DiskImageOpen(
    DiskImage* image, const char* path, uint32_t size, DiskImageClock now_us) {
  return DiskImageOpenSizes(image, path, &size, 1, now_us);
}

const char* DiskImageDescribeStatus(DiskImageStatus status) {
  const size_t num_statuses =
      sizeof(kStatusDescriptions) / sizeof(kStatusDescriptions[0]);
  return (size_t)status < num_statuses ? kStatusDescriptions[status]
                                       : "unknown";
}

void DiskImageName(const char* path, char name[kDiskImageNameLength + 1]) {
  const char* slash = strrchr(path, '/');
  const char* start = slash != NULL ? slash + 1 : path;
  const size_t length = strlen(start);
  const size_t kept =
      length > kDiskImageNameLength ? kDiskImageNameLength - 1 : length;
  for (size_t i = 0; i < kept; ++i) {
    name[i] = (char)toupper((unsigned char)start[i]);
  }
  if (length > kDiskImageNameLength) {
    name[kept] = '~';
    name[kept + 1] = '\0';
  } else {
    name[kept] = '\0';
  }
}

// Move the card's file position to a sector of the image.
static bool SeekSector(DiskImage* image, int32_t index) {
  return f_lseek(&image->file, (FSIZE_t)index * kSectorSize) == FR_OK;
}

static void WriteBackSector(DiskImage* image) {
  if (!image->is_sector_dirty) {
    return;
  }
  const uint64_t start_us = NowUs(image);
  UINT written = 0;
  if (!SeekSector(image, image->sector_index) ||
      f_write(&image->file, image->sector, kSectorSize, &written) != FR_OK ||
      written != kSectorSize) {
    ++image->stats.num_errors;
  }
  ++image->stats.num_sector_writes;
  image->stats.write_us += NowUs(image) - start_us;
  image->is_sector_dirty = false;
}

// Bring a sector of the image into memory, writing back the one it replaces
// if the guest changed it.
static void LoadSector(DiskImage* image, int32_t index) {
  if (index == image->sector_index) {
    return;
  }
  WriteBackSector(image);
  const uint64_t start_us = NowUs(image);
  UINT read = 0;
  image->sector_index = index;
  if (!SeekSector(image, index) ||
      f_read(&image->file, image->sector, kSectorSize, &read) != FR_OK ||
      read != kSectorSize) {
    for (uint32_t i = 0; i < kSectorSize; ++i) {
      image->sector[i] = kOpenBusByte;
    }
    ++image->stats.num_errors;
  }
  ++image->stats.num_sector_reads;
  image->stats.read_us += NowUs(image) - start_us;
}

uint8_t DiskImageReadByte(DiskImage* image, uint32_t offset) {
  if (image->status != kDiskImageOpen || offset >= image->size) {
    return kOpenBusByte;
  }
  LoadSector(image, (int32_t)(offset / kSectorSize));
  return image->sector[offset % kSectorSize];
}

void DiskImageWriteByte(DiskImage* image, uint32_t offset, uint8_t value) {
  if (image->status != kDiskImageOpen || offset >= image->size) {
    return;
  }
  LoadSector(image, (int32_t)(offset / kSectorSize));
  image->sector[offset % kSectorSize] = value;
  image->is_sector_dirty = true;
  if (offset % kSectorSize == kSectorSize - 1) {
    WriteBackSector(image);
  }
}

bool DiskImageReadSectors(
    DiskImage* image, uint32_t index, uint8_t* data, uint32_t num_sectors) {
  if (image->status != kDiskImageOpen) {
    return false;
  }
  const uint32_t total_sectors = image->size / kSectorSize;
  if (index > total_sectors || num_sectors > total_sectors - index) {
    return false;
  }
  // The held sector may have bytes the card does not.
  WriteBackSector(image);
  const uint64_t start_us = NowUs(image);
  const UINT length = num_sectors * kSectorSize;
  UINT read = 0;
  const bool is_ok = SeekSector(image, (int32_t)index) &&
                     f_read(&image->file, data, length, &read) == FR_OK &&
                     read == length;
  if (!is_ok) {
    ++image->stats.num_errors;
  }
  image->stats.num_sector_reads += num_sectors;
  image->stats.read_us += NowUs(image) - start_us;
  return is_ok;
}

bool DiskImageWriteSectors(
    DiskImage* image, uint32_t index, const uint8_t* data,
    uint32_t num_sectors) {
  if (image->status != kDiskImageOpen) {
    return false;
  }
  const uint32_t total_sectors = image->size / kSectorSize;
  if (index > total_sectors || num_sectors > total_sectors - index) {
    return false;
  }
  WriteBackSector(image);
  // The held sector may be one of these, which would leave it stale.
  image->sector_index = kNoSector;
  const uint64_t start_us = NowUs(image);
  const UINT length = num_sectors * kSectorSize;
  UINT written = 0;
  const bool is_ok = SeekSector(image, (int32_t)index) &&
                     f_write(&image->file, data, length, &written) == FR_OK &&
                     written == length;
  if (!is_ok) {
    ++image->stats.num_errors;
  }
  image->stats.num_sector_writes += num_sectors;
  image->stats.write_us += NowUs(image) - start_us;
  return is_ok;
}

void DiskImageClose(DiskImage* image) {
  if (image->status == kDiskImageOpen) {
    WriteBackSector(image);
    f_close(&image->file);
  }
  image->status = kDiskImageEjected;
  image->is_sector_dirty = false;
  image->sector_index = kNoSector;
}
