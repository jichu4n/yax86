// FatFs adapter for reading and atomically updating logfmt configuration files
// (config_file.h) on a mounted FatFs volume.
#ifndef YAX86_SHARED_CONFIG_CONFIG_FILE_FATFS_H
#define YAX86_SHARED_CONFIG_CONFIG_FILE_FATFS_H

#include <stdbool.h>
#include <stdint.h>

#include "shared/config/config_file.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// Read the file at path on the mounted FatFs volume, handing each pair to take
// in the order written. Anything but kConfigFileOk comes with problem
// described - one in a line naming its line number, "line 2: ...".
ConfigFileResult ConfigFileFatFsRead(
    const char* path, ConfigFileTakePair take, void* context,
    char problem[kConfigFileProblemLength + 1]);

// Set each key to its value in the file at path on the mounted FatFs volume,
// creating the file if there is none, for up to kConfigFileMaxSettings
// settings. The new file is written in full beside the old, with the extension
// ".new", before taking its place, so a write cut short leaves the old one.
// Returns false, with problem described, if the file could not be read, would
// be longer than kConfigFileMaxBytes, or could not be written.
bool ConfigFileFatFsUpdate(
    const char* path, const ConfigFileSetting* settings, uint8_t num_settings,
    char problem[kConfigFileProblemLength + 1]);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_CONFIG_CONFIG_FILE_FATFS_H
