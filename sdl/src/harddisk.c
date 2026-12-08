#include "harddisk.h"

#include <stdio.h>

#include "app_log.h"
#include "shared/disk/hard_disk_geometry.h"

enum {
#ifdef __EMSCRIPTEN__
  // Emscripten has no --hdd flag and only attaches the default 10MB blank
  // disk; sizing for the 504MB native limit would grow every browser tab's
  // WASM linear memory.
  kMaxHardDiskImageSize = Y_HDC_GEOMETRY_10MB_IMAGE_SIZE,
#else
  // Untouched pages of a static BSS array cost no physical RAM on native
  // hosts, so sizing to the maximum accepted image avoids dynamic allocation.
  kMaxHardDiskImageSize = kHardDiskMaxImageSize,
#endif
};

// The mounted image, held in memory for the lifetime of the program. A blank
// disk is all zeroes, which is what an unpartitioned drive looks like.
static uint8_t g_hdd_image[kMaxHardDiskImageSize];
static uint32_t g_hdd_image_size = 0;

static uint8_t HardDiskReadByte(
    Y_UNUSED void* context, Y_UNUSED uint8_t drive, uint32_t offset) {
  return offset < g_hdd_image_size ? g_hdd_image[offset] : 0xFF;
}

static void HardDiskWriteByte(
    Y_UNUSED void* context, Y_UNUSED uint8_t drive, uint32_t offset,
    uint8_t value) {
  if (offset < g_hdd_image_size) {
    g_hdd_image[offset] = value;
  }
}

bool HardDiskAttach(YPlatformState* platform, const char* path) {
  YHDCDriveGeometry geometry = YHDCGeometry10MB;
  uint32_t image_size = Y_HDC_GEOMETRY_10MB_IMAGE_SIZE;

  if (path) {
    FILE* file = fopen(path, "rb");
    if (!file) {
      APP_ERROR("hard_disk_open_failed", Y_LOG_STRING("path", path));
      return false;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
      fclose(file);
      APP_ERROR("hard_disk_open_failed", Y_LOG_STRING("path", path));
      return false;
    }
    const long file_size = ftell(file);
    if (file_size < 0 || (unsigned long)file_size > kMaxHardDiskImageSize ||
        !HardDiskGeometryIsValidImageSize((uint32_t)file_size)) {
      fclose(file);
      APP_ERROR(
          "hard_disk_wrong_size", Y_LOG_STRING("path", path),
          Y_LOG_UINT("min_bytes", kHardDiskMinImageSize),
          Y_LOG_UINT("max_bytes", kMaxHardDiskImageSize));
      return false;
    }
    if (fseek(file, 0, SEEK_SET) != 0) {
      fclose(file);
      APP_ERROR("hard_disk_open_failed", Y_LOG_STRING("path", path));
      return false;
    }
    image_size = (uint32_t)file_size;
    const size_t bytes_read = fread(g_hdd_image, 1, image_size, file);
    const bool is_eof = fgetc(file) == EOF;
    fclose(file);

    if (bytes_read != image_size || !is_eof) {
      APP_ERROR("hard_disk_read_failed", Y_LOG_STRING("path", path));
      return false;
    }
    if (!HardDiskGeometryFromImage(g_hdd_image, image_size, &geometry)) {
      APP_ERROR("hard_disk_invalid_geometry", Y_LOG_STRING("path", path));
      return false;
    }
  }

  g_hdd_image_size = image_size;
  platform->hdc.config.read_image_byte = HardDiskReadByte;
  platform->hdc.config.write_image_byte = HardDiskWriteByte;
  if (!YHDCAttachDrive(&platform->hdc, 0, &geometry)) {
    g_hdd_image_size = 0;
    return false;
  }
  APP_DEBUG(
      "hard_disk_attached", Y_LOG_STRING("path", path ? path : ""),
      Y_LOG_BOOL("blank", path == NULL), Y_LOG_UINT("bytes", g_hdd_image_size),
      Y_LOG_UINT("cylinders", geometry.num_cylinders),
      Y_LOG_UINT("heads", geometry.num_heads),
      Y_LOG_UINT("sectors_per_track", geometry.num_sectors_per_track));
  return true;
}
