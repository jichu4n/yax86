#include "vm_config.h"

#include <stdio.h>

#include "disk_image.h"
#include "pico/platform.h"
#include "runtime_log.h"
#include "shared/vm/vm_config_fatfs.h"

static __noinline void LogIgnored(
    const char* path, const char* key, const char* value, void* context) {
  (void)context;
  if (value == NULL) {
    SYSTEM_WARN(
        "vm_config_key_ignored", Y_LOG_STRING("path", path),
        Y_LOG_STRING("key", key));
  } else {
    SYSTEM_WARN(
        "vm_config_value_ignored", Y_LOG_STRING("path", path),
        Y_LOG_STRING("key", key), Y_LOG_STRING("value", value));
  }
}

bool VMConfigRead(
    const VMEntry* vm, VMConfig* config, char problem[kVMProblemLength + 1]) {
  if (DiskImageMountCard() != kDiskImageOpen) {
    VMConfigInit(vm, config);
    snprintf(problem, kVMProblemLength + 1, "no SD card to read");
    return false;
  }
  return VMConfigFatFsRead(vm, config, LogIgnored, NULL, problem);
}
