#include "disk_image.h"

#include "pico/time.h"
#include "sdcard.h"

static FATFS g_volume;
static bool g_did_try_mount;
static DiskImageStatus g_mount_status;

void DiskImageUnmountCard(void) {
  if (g_did_try_mount && g_mount_status == kDiskImageOpen) {
    f_mount(NULL, "", 0);
  }
  g_did_try_mount = false;
}

DiskImageStatus DiskImageMountCard(void) {
  if (g_did_try_mount) {
    return g_mount_status;
  }
  g_did_try_mount = true;
  g_mount_status = kDiskImageOpen;
  if (!SdcardIsInserted()) {
    g_mount_status = kDiskImageNoCard;
  } else {
    // Mounting at once, rather than at the first access, is what brings the
    // card up, and says whether it answered.
    const FRESULT mounted = f_mount(&g_volume, "", 1);
    if (mounted == FR_NOT_READY || mounted == FR_DISK_ERR) {
      g_mount_status = kDiskImageCardNotAnswering;
    } else if (mounted != FR_OK) {
      g_mount_status = kDiskImageNoFilesystem;
    }
  }
  return g_mount_status;
}

bool DiskImageEnsureCardMounted(void) {
  return DiskImageMountCard() == kDiskImageOpen;
}

DiskImageStatus DiskImageOpenSizes(
    DiskImage* image, const char* path, const uint32_t* sizes,
    uint8_t num_sizes) {
  const DiskImageStatus mounted = DiskImageMountCard();
  if (mounted != kDiskImageOpen) {
    image->path = path;
    image->status = mounted;
    return mounted;
  }
  return DiskImageFatFsOpenSizes(image, path, sizes, num_sizes, time_us_64);
}

DiskImageStatus DiskImageOpen(
    DiskImage* image, const char* path, uint32_t size) {
  return DiskImageOpenSizes(image, path, &size, 1);
}
