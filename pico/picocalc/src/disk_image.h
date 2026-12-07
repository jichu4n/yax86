// PicoCalc wrapper over shared/disk/disk_image_fatfs.h: mounts the SD card
// lazily on first access, unmounts it for USB mass storage, and binds Pico's
// time_us_64() clock.
#ifndef YAX86_PICOCALC_DISK_IMAGE_H
#define YAX86_PICOCALC_DISK_IMAGE_H

#include "shared/disk/disk_image_fatfs.h"

// Open the image at path on the card, mounting the card first, which must be
// one of sizes[0..num_sizes) bytes long, and return whether it opened. The
// result is also kept in image->status, and its byte length in image->size.
DiskImageStatus DiskImageOpenSizes(
    DiskImage* image, const char* path, const uint32_t* sizes,
    uint8_t num_sizes);

// Open the image at path on the card, mounting the card first, which must be
// exactly size bytes, and return whether it opened.
DiskImageStatus DiskImageOpen(
    DiskImage* image, const char* path, uint32_t size);

// Mount the card's volume, the first time an image or this asks, and return
// whether it is mounted: kDiskImageOpen if it is, and why not if it is not.
DiskImageStatus DiskImageMountCard(void);

// Mount the card's volume if needed and return whether it is ready to read.
bool DiskImageEnsureCardMounted(void);

// Unmount the card's volume, so that something else can have the card - a
// computer over USB - and the next DiskImageMountCard() mounts it afresh,
// reading what that something changed. No file may be open.
void DiskImageUnmountCard(void);

#endif  // YAX86_PICOCALC_DISK_IMAGE_H
