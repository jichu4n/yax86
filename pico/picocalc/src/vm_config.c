#include "vm_config.h"

#include <stdio.h>

#include "disk_image.h"
#include "pico/platform.h"
#include "runtime_log.h"
#include "shared/vm/vm_config_fatfs.h"

static __noinline void LogIgnoredKey(
    const char* path, const char* key, void* context) {
  (void)context;
  SYSTEM_WARN(
      "vm_config_key_ignored", Y_LOG_STRING("path", path),
      Y_LOG_STRING("key", key));
}

bool VMConfigRead(
    const VMEntry* vm, VMConfig* config, char problem[kVMProblemLength + 1]) {
  if (DiskImageMountCard() != kDiskImageOpen) {
    VMConfigInit(vm, config);
    snprintf(problem, kVMProblemLength + 1, "no SD card to read");
    return false;
  }
  return VMConfigFatFsRead(vm, config, LogIgnoredKey, NULL, problem);
}
