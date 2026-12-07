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

typedef struct VMMemoryScreenConfig {
  // Initial selection in KB, and where the chosen size is written on
  // selection. Must outlive the screen.
  uint16_t* chosen;
  // Guest memory size in bytes above which presets are labelled "(paged)".
  // Pass Y_PLATFORM_MAX_CONVENTIONAL_MEMORY_SIZE on hosts that never page.
  uint32_t direct_memory_limit_bytes;
  // Status-row key legend, or NULL for kListBoxHint. Must outlive the screen
  // if non-NULL.
  const char* hint;
} VMMemoryScreenConfig;

// Format memory_kb as "<N>K", or "<N>K (paged)" when it exceeds
// direct_memory_limit_bytes.
void VMMemoryFormat(
    uint16_t memory_kb, uint32_t direct_memory_limit_bytes, char* buffer,
    size_t size);

// Show the memory sizes, with the preset matching or closest to *config->chosen
// selected. Choosing one writes it in KB to *config->chosen before the screen
// goes back. config may live on the stack; its pointed-to objects must outlive
// the screen.
ScreenResult VMMemoryScreenOpen(const VMMemoryScreenConfig* config);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_VM_MEMORY_SCREEN_H
