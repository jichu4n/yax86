#include "shared/boot/boot_watcher.h"

#include <stddef.h>

enum {
  // The 80x25 text screen, which the boot is watched through. Character and
  // attribute alternate, so the characters are the even bytes.
  kScreenColumns = 80,
  kScreenRows = 25,
  kNumScreenCells = kScreenColumns * kScreenRows,
  kBytesPerScreenCell = 2,
  kFirstPrintableCharacter = 0x20,
  kFirstNonPrintableCharacter = 0x7F,

  // Set 1 scancode for Enter, which answers DOS's date and time questions.
  kEnterScancode = 0x1C,
};

// The character in a text screen cell, with anything unprintable read as a
// space so that the screen matches the way it looks.
static char ScreenCharacter(const uint8_t* vram, uint16_t cell) {
  const uint8_t value = vram[cell * kBytesPerScreenCell];
  return (value >= kFirstPrintableCharacter &&
          value < kFirstNonPrintableCharacter)
             ? (char)value
             : ' ';
}

static bool ScreenContains(const uint8_t* vram, const char* needle) {
  for (uint16_t start = 0; start < kNumScreenCells; ++start) {
    uint16_t i = 0;
    while (needle[i] != '\0' && start + i < kNumScreenCells &&
           ScreenCharacter(vram, (uint16_t)(start + i)) == needle[i]) {
      ++i;
    }
    if (needle[i] == '\0') {
      return true;
    }
  }
  return false;
}

static BootStage AdvanceBoot(
    BootStage stage, const uint8_t* vram, YKeyboardState* keyboard) {
  switch (stage) {
    case kBootStagePowerOn:
      if (ScreenContains(vram, "Enter new date")) {
        if (keyboard != NULL) {
          YKeyboardHandleKeyPress(keyboard, kEnterScancode);
        }
        return kBootStageAnsweringDate;
      }
      break;
    case kBootStageAnsweringDate:
      if (ScreenContains(vram, "Enter new time")) {
        if (keyboard != NULL) {
          YKeyboardHandleKeyPress(keyboard, kEnterScancode);
        }
        return kBootStageAnsweringTime;
      }
      break;
    case kBootStageAnsweringTime:
      if (ScreenContains(vram, "A>")) {
        return kBootStagePrompt;
      }
      break;
    case kBootStagePrompt:
    case kBootStageFailed:
      break;
  }
  return stage;
}

void BootWatcherInit(BootWatcher* watcher) {
  watcher->stage = kBootStagePowerOn;
  watcher->next_poll_cycles = kBootWatcherPollCycles;
}

bool BootWatcherIsOver(const BootWatcher* watcher) {
  return watcher->stage == kBootStagePrompt ||
         watcher->stage == kBootStageFailed;
}

bool BootWatcherPoll(
    BootWatcher* watcher, const uint8_t* vram, YKeyboardState* keyboard,
    uint64_t guest_cycles) {
  if (BootWatcherIsOver(watcher)) {
    return false;
  }
  const uint64_t max_boot_cycles = (uint64_t)kBootWatcherMaxEmulatedSeconds *
                                   Y_PLATFORM_CPU_CYCLES_PER_SECOND;
  if (guest_cycles >= max_boot_cycles) {
    watcher->stage = kBootStageFailed;
    return true;
  }
  if (guest_cycles < watcher->next_poll_cycles) {
    return false;
  }
  do {
    watcher->next_poll_cycles += kBootWatcherPollCycles;
  } while (watcher->next_poll_cycles <= guest_cycles);

  const BootStage next = AdvanceBoot(watcher->stage, vram, keyboard);
  if (next == watcher->stage) {
    return false;
  }
  watcher->stage = next;
  return true;
}

bool BootWatcherFail(BootWatcher* watcher) {
  if (BootWatcherIsOver(watcher)) {
    return false;
  }
  watcher->stage = kBootStageFailed;
  return true;
}

const char* BootWatcherStageName(BootStage stage) {
  switch (stage) {
    case kBootStagePowerOn:
      return "power_on";
    case kBootStageAnsweringDate:
      return "date_prompt";
    case kBootStageAnsweringTime:
      return "time_prompt";
    case kBootStagePrompt:
      return "prompt";
    case kBootStageFailed:
      return "failed";
  }
  return "unknown";
}
