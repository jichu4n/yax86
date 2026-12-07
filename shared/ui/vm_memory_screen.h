// Memory, from a VM's configuration: 128K, 256K, 384K, 512K or 640K, with
// "(paged)" on sizes above the host's direct-memory limit.
#ifndef YAX86_SHARED_UI_VM_MEMORY_SCREEN_H
#define YAX86_SHARED_UI_VM_MEMORY_SCREEN_H

#include <stddef.h>
#include <stdint.h>

#include "shared/ui/screen.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  // Longest label VMMemoryFormat() produces ("640K (paged)", 12 characters),
  // with room for any uint16_t.
  kVMMemoryLabelLength = 23,
};

// Format memory_kb as "<N>K", or "<N>K (paged)" when it exceeds
// direct_memory_limit_bytes.
void VMMemoryFormat(
    uint16_t memory_kb, uint32_t direct_memory_limit_bytes, char* buffer,
    size_t size);

// Show the memory sizes, with the preset matching or closest to *chosen
// selected. Choosing one writes it in KB to *chosen before the screen goes
// back. direct_memory_limit_bytes is the threshold above which presets are
// labelled "(paged)" (pass Y_PLATFORM_MAX_CONVENTIONAL_MEMORY_SIZE on hosts
// that never page). chosen must outlive the screen.
ScreenResult VMMemoryScreenOpen(
    uint16_t* chosen, uint32_t direct_memory_limit_bytes);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_VM_MEMORY_SCREEN_H
