#include "config_file.h"

#include <stdio.h>

#include "disk_image.h"
#include "shared/config/config_file_fatfs.h"

ConfigFileResult ConfigFileRead(
    const char* path, ConfigFileTakePair take, void* context,
    char problem[kConfigFileProblemLength + 1]) {
  problem[0] = '\0';
  if (DiskImageMountCard() != kDiskImageOpen) {
    snprintf(problem, kConfigFileProblemLength + 1, "no SD card to read");
    return kConfigFileMissing;
  }
  return ConfigFileFatFsRead(path, take, context, problem);
}

bool ConfigFileUpdate(
    const char* path, const ConfigFileSetting* settings, uint8_t num_settings,
    char problem[kConfigFileProblemLength + 1]) {
  problem[0] = '\0';
  if (DiskImageMountCard() != kDiskImageOpen) {
    snprintf(problem, kConfigFileProblemLength + 1, "no SD card to write");
    return false;
  }
  return ConfigFileFatFsUpdate(path, settings, num_settings, problem);
}
