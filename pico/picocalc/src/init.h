// Initializing the system at startup, before either mode runs: the fault and
// clock-trial markers the last start may have left, USB serial, runtime logs,
// the system clock (and its flash divider and core voltage), the PSRAM, the
// LCD on core 1, the keyboard controller and the speaker. What it found is an
// InitStatus, which the report and the status page give.
//
// Raising the clock and starting the PSRAM are each done with the watchdog
// armed, and markers in RAM that startup does not clear, so that a hang in
// either reboots into a safe start. A non-default clock (300 or 360MHz) stays
// on trial for 30 seconds with the watchdog armed; a hang, PSRAM self-test
// failure or hard fault reverts it to 250MHz and saves that back to
// yax86/yax86.cfg. A hard fault at the default clock reboots with a marker
// that leaves paging off for the start after.
#ifndef YAX86_PICOCALC_INIT_H
#define YAX86_PICOCALC_INIT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// What became of the request to raise the system clock.
typedef enum OverclockResult {
  // Built for the stock clock, so none was asked for.
  kOverclockNotRequested = 0,
  kOverclockApplied,
  // The PLL cannot make the clock asked for, so the stock one stays.
  kOverclockPLLCannot,
  // The last start hung raising it, so this one runs at the stock clock.
  kOverclockSkippedAfterHang,
  // A non-default clock failed its trial and was reverted to 250MHz.
  kOverclockReverted,
} OverclockResult;

// Why a non-default clock was reverted to 250MHz on this start.
typedef enum ClockRevertReason {
  kClockRevertNone = 0,
  kClockRevertHang,
  kClockRevertPsramFailed,
  kClockRevertHardFault,
  kClockRevertWatchdog,
} ClockRevertReason;

// What initializing the system found.
typedef struct InitStatus {
  // What became of raising the system clock.
  OverclockResult overclock;
  // Whether this start reverted a non-default clock to 250MHz, why, and the
  // clock in kHz that failed.
  ClockRevertReason clock_revert;
  uint32_t reverted_from_khz;
  // Whether a non-default clock is still inside its trial window.
  bool is_clock_on_trial;
  // The clock the LCD's SPI bus runs at, in Hz.
  uint32_t lcd_spi_hz;
  // Whether the keyboard controller answered when asked its firmware's
  // version, and the version it gave, as 0x16 for v1.6, or 0 for one older
  // than v1.6, which cannot say.
  bool did_southbridge_answer;
  uint8_t southbridge_version;
  // Whether the last start ended in a hard fault at the default or stock
  // clock, which leaves paging off for this one.
  bool is_after_fault;
} InitStatus;

// Initialize the system, recording what was found in *status. Call once, at
// startup, after painting the stacks.
void InitSystem(InitStatus* status);

// Feed the trial watchdog while a non-default clock is on trial, and disarm
// it once the trial window passes. Cheap no-op when not on trial.
void InitClockTrialTick(void);

// Disarm any active trial watchdog and clear the trial marker before an
// intentional reboot (Reset or Power off), so the reboot is not mistaken for
// a trial failure.
void InitPrepareForReboot(void);

// What became of the overclock, as the report names it.
const char* InitOverclockName(OverclockResult overclock);

// Why a clock was reverted, as a logfmt token and as a status message
// ("Reverted clock from 360MHz to 250MHz: ...").
const char* InitClockRevertName(ClockRevertReason reason);
void InitFormatClockRevert(const InitStatus* status, char* buffer, size_t size);

// Write the keyboard controller's firmware version into buffer, size bytes
// long: such as v1.6, or why it is not known.
void InitFormatKeyboardVersion(
    const InitStatus* status, char* buffer, size_t size);

#endif  // YAX86_PICOCALC_INIT_H
