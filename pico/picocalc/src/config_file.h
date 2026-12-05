// PicoCalc wrapper around shared/config/config_file_fatfs.h that lazily mounts
// the SD card through DiskImageMountCard() before reading or updating.
#ifndef YAX86_PICOCALC_CONFIG_FILE_H
#define YAX86_PICOCALC_CONFIG_FILE_H

#include <stdbool.h>
#include <stdint.h>

#include "shared/config/config_file.h"

// Mount the card if needed and read the config file at path via
// ConfigFileFatFsRead().
ConfigFileResult ConfigFileRead(
    const char* path, ConfigFileTakePair take, void* context,
    char problem[kConfigFileProblemLength + 1]);

// Mount the card if needed and atomically update the config file at path via
// ConfigFileFatFsUpdate().
bool ConfigFileUpdate(
    const char* path, const ConfigFileSetting* settings, uint8_t num_settings,
    char problem[kConfigFileProblemLength + 1]);

#endif  // YAX86_PICOCALC_CONFIG_FILE_H
