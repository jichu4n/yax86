// Size entry for a new blank hard disk image: a screen asking for the target
// size in megabytes (2 to 504), rounded to whole cylinders.
#ifndef YAX86_SHARED_UI_VM_HARD_DISK_SIZE_SCREEN_H
#define YAX86_SHARED_UI_VM_HARD_DISK_SIZE_SCREEN_H

#include <stdbool.h>
#include <stdint.h>

#include "shared/ui/screen.h"
#include "shared/ui/vm_manager.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// Ask for a new blank hard disk's target size in megabytes (2 to 504).
// Prefills with *size_bytes rounded to megabytes when non-zero, or 20MB
// otherwise. When confirmed, writes the cylinder-rounded byte size to
// *size_bytes, sets *did_confirm to true, and goes back. An empty or
// out-of-range value reports a problem through vm_manager and stays on the
// screen. vm_manager, size_bytes and did_confirm must outlive the screen.
ScreenResult VMHardDiskSizeScreenOpen(
    const VMManager* vm_manager, uint32_t* size_bytes, bool* did_confirm);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_VM_HARD_DISK_SIZE_SCREEN_H
