// Floppy drive mechanism type, from a floppy drive's configuration: 360KB,
// 720KB, 1.2MB or 1.44MB, and Disabled first for a drive that can be left out
// of the machine (floppy disk 2).
#ifndef YAX86_SHARED_UI_VM_FLOPPY_TYPE_SCREEN_H
#define YAX86_SHARED_UI_VM_FLOPPY_TYPE_SCREEN_H

#include <stdbool.h>

#include "core/fdc.h"
#include "shared/ui/screen.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

typedef struct VMFloppyTypeScreenConfig {
  // Initial drive mechanism type, and where the chosen type is written on
  // selection. Must outlive the screen.
  YFDCDriveType* chosen;
  // Whether the drive is present, or NULL for a drive that cannot be disabled
  // (e.g. FD1). Must outlive the screen if non-NULL.
  bool* is_present;
  // Status-row key legend, or NULL for kListBoxHint. Must outlive the screen
  // if non-NULL.
  const char* hint;
} VMFloppyTypeScreenConfig;

// Show the floppy drive types, preceded by Disabled when config->is_present is
// not NULL. Choosing a type writes it to *config->chosen (and sets
// *config->is_present = true when non-NULL); choosing Disabled clears
// *config->is_present. config may live on the stack; its pointed-to objects
// must outlive the screen.
ScreenResult VMFloppyTypeScreenOpen(const VMFloppyTypeScreenConfig* config);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_VM_FLOPPY_TYPE_SCREEN_H
