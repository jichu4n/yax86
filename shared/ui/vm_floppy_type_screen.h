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

// Show the floppy drive types, preceded by Disabled when is_present is not
// NULL (for a drive that can be left out, such as FD2). Choosing a type writes
// it to *chosen (and sets *is_present = true when non-NULL); choosing Disabled
// clears *is_present. chosen and is_present must outlive the screen.
ScreenResult VMFloppyTypeScreenOpen(YFDCDriveType* chosen, bool* is_present);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_VM_FLOPPY_TYPE_SCREEN_H
