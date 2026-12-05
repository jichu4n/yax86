// The machine, on a task of its own on the second core: the built-in MS-DOS
// 3.30 floppy in drive A, 640KB of guest RAM directly in the PSRAM, the CGA,
// paced to real time a batch at a time. Between batches it takes keys, runs
// debug commands and hands the display its frames and status row.
#ifndef YAX86_TDECK_EMULATOR_H
#define YAX86_TDECK_EMULATOR_H

#include "shared/fonts/font_4x9.h"

// Start the emulator's task. The console, display and keyboard must be up.
void EmulatorStart(Font4x9 font);

#endif  // YAX86_TDECK_EMULATOR_H
