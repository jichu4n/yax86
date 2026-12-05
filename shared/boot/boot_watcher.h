// Watches MS-DOS 3.30 boot in text VRAM and answers the date and time prompts
// with Enter until the A> prompt appears (or the boot times out). Shared by
// board runtimes so the boot matches the dos-boot workload.
#ifndef YAX86_SHARED_BOOT_WATCHER_H
#define YAX86_SHARED_BOOT_WATCHER_H

#include <stdbool.h>
#include <stdint.h>

#include "core/keyboard.h"
#include "core/platform.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  // Emulated cycles between looks at the screen, 20 a second.
  kBootWatcherPollCycles = Y_PLATFORM_CPU_CYCLES_PER_SECOND / 20,
  // How much emulated time a boot may take before it is taken to have gone
  // wrong. Reaching the prompt takes under six emulated seconds.
  kBootWatcherMaxEmulatedSeconds = 30,
};

// How far the boot has got. DOS asks for the date and then the time before it
// gives a prompt.
typedef enum BootStage {
  kBootStagePowerOn = 0,
  kBootStageAnsweringDate,
  kBootStageAnsweringTime,
  kBootStagePrompt,
  kBootStageFailed,
} BootStage;

typedef struct BootWatcher {
  // Current stage of the MS-DOS boot sequence.
  BootStage stage;
  // Next guest_cycles value (4.77MHz-equivalent) at which to scan VRAM.
  uint64_t next_poll_cycles;
} BootWatcher;

// Initialize watcher to the start of a boot.
void BootWatcherInit(BootWatcher* watcher);

// Whether the boot has finished, either reaching the prompt or failing.
bool BootWatcherIsOver(const BootWatcher* watcher);

// Advance watcher at guest_cycles (4.77MHz-equivalent emulated cycles), reading
// 80x25 text cells from vram and sending Enter through keyboard when DOS asks
// for the date or time. Returns true if watcher->stage changed.
bool BootWatcherPoll(
    BootWatcher* watcher, const uint8_t* vram, YKeyboardState* keyboard,
    uint64_t guest_cycles);

// Mark the boot as failed (for instance, when the VM halts unexpectedly).
// Returns true if watcher->stage changed.
bool BootWatcherFail(BootWatcher* watcher);

// Short log/report name for a boot stage.
const char* BootWatcherStageName(BootStage stage);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_BOOT_WATCHER_H
