// Real-time pacing, batch execution, and Max-mode adaptive speed control for
// board runtimes.
//
// The VM is paced between ~10ms batches (kPacerCyclesPerBatch at 4.77MHz) and
// nothing else, so pacing cannot move anything the guest sees: the same batches
// run whether or not there is time to spare. Time and sleeping stay in the
// caller: PacerStep() reports how far ahead guest time is (and the absolute due
// timestamp), and the board sleeps with its own primitive and calls
// PacerAddWaited().
//
// In Max mode, target_x100 holds the target cycles-per-PIT-tick ratio in
// hundredths (400 = 4.77MHz) in quarter-ratio steps (25 = 0.25 of a ratio,
// 6.25% of 4.77MHz), and PacerRunBatch() alternates adjacent integer ratios via
// a Bresenham phase accumulator so the average matches target_x100.
#ifndef YAX86_SHARED_PACING_PACER_H
#define YAX86_SHARED_PACING_PACER_H

#include <stdbool.h>
#include <stdint.h>

#include "core/platform.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  // Emulated cycles per pass of the run loop at 4.77MHz, about ten
  // milliseconds of guest time - the same batch pico/bench runs - and its
  // length in PIT ticks so higher clock ratios keep the same batch cadence.
  kPacerCyclesPerBatch = 48000,
  kPacerPITTicksPerBatch = kPacerCyclesPerBatch /
      Y_PLATFORM_CYCLES_PER_PIT_TICK,

  kPacerMicrosecondsPerSecond = 1000 * 1000,

  // How far behind real time the VM may fall and still make it up by running
  // flat out. Past this the lag is dropped instead, so that a long stall is
  // not followed by a burst of emulation at full speed.
  kPacerMaxLagUs = 100 * 1000,

  // Max-mode speed controller tuning. The target cycles-per-PIT-tick ratio is
  // kept in hundredths (400 = 4.77MHz) in quarter-ratio steps (25 = 0.25 of a
  // ratio, 6.25% of 4.77MHz).
  kPacerRatioScale = 100,
  kPacerMinRatioX100 = Y_PLATFORM_CYCLES_PER_PIT_TICK * kPacerRatioScale,
  kPacerMaxRatioX100 = Y_PLATFORM_MAX_CYCLES_PER_PIT_TICK * kPacerRatioScale,
  // Quantization step for target_x100, in hundredths of a ratio (0.25).
  kPacerSpeedStepX100 = 25,
  // Headroom left below measured throughput when stepping up, in hundredths of
  // a ratio (0.20, ~5% of 4.77MHz).
  kPacerSpeedHeadroomX100 = 20,
  // Busy-time window over which PacerUpdateMaxSpeed() measures sustained
  // throughput before stepping up.
  kPacerSpeedWindowUs = 250 * 1000,
  // Pacing lag threshold at which PacerStep() steps target_x100 down
  // immediately (well before kPacerMaxLagUs = 100ms drops guest time, leaving
  // most of the 100ms cushion intact for SD I/O stalls), and the step-down
  // amount in hundredths of a ratio (0.50).
  kPacerLagStepDownUs = 15 * 1000,
  kPacerLagStepDownX100 = 50,
  // Batches averaging more than this many active CPU cycles per retired
  // instruction are dominated by HLT waits or bulk REP runs, so
  // PacerUpdateMaxSpeed() excludes them from stepping up.
  kPacerMaxCyclesPerBusyInstruction = 64,
};

// Details of a Max-mode target ratio change, for the board to log.
typedef struct PacerSpeedChange {
  // Whether target_x100 changed.
  bool did_change;
  // Previous target cycles-per-PIT-tick ratio, in hundredths.
  uint32_t old_target_x100;
  // New target cycles-per-PIT-tick ratio, in hundredths.
  uint32_t new_target_x100;
  // Short reason string ("throughput", "lag", or "drop") when did_change is
  // true.
  const char* reason;
  // Driving measurement: measured_x100 for "throughput", or lag_us for "lag"
  // and "drop".
  uint64_t signal;
} PacerSpeedChange;

// Outcome of PacerStep(), telling the board whether to wait and whether
// Max-mode speed changed.
typedef struct PacerStepResult {
  // Microseconds guest time is ahead of now_us (0 when behind or on time).
  uint64_t ahead_us;
  // Host timestamp (microseconds) at which guest time catches up. Valid when
  // ahead_us > 0.
  uint64_t due_us;
  // Lag in microseconds dropped on this step (0 if within kPacerMaxLagUs).
  uint64_t dropped_us;
  // Any Max-mode step-down triggered by lag or a drop on this step.
  PacerSpeedChange speed_change;
} PacerStepResult;

// Clock, pacing statistics, and Max-mode adaptive speed controller state.
typedef struct Pacer {
  // CPU cycles retired since power on. The platform's own counter is 32 bits,
  // so this is accumulated from per-batch deltas, which unsigned subtraction
  // keeps right across a wrap.
  uint64_t cycles;
  // Guest emulated time since power on, in 4.77MHz-equivalent cycles
  // (Y_PLATFORM_CYCLES_PER_PIT_TICK per PIT tick), with the fractional
  // remainder (< cycles_per_pit_tick) kept in guest_cycles_rem so ratio
  // changes introduce no rounding drift. Equal to cycles at 4.77MHz.
  uint64_t guest_cycles;
  // Fractional numerator for guest_cycles, always < current ratio.
  uint32_t guest_cycles_rem;
  // Platform ticks value at the end of the last batch, for wrap-safe deltas.
  uint32_t last_ticks;
  // Retired CPU instructions accumulated across PacerRunBatch() calls.
  uint64_t instructions;

  // Host timestamp (microseconds) at power on.
  uint64_t start_us;
  // Host timestamp at which guest emulated time and real time last agreed.
  uint64_t anchor_us;
  // Guest time (4.77MHz-equivalent cycles) corresponding to anchor_us.
  uint64_t anchor_guest_cycles;

  // Host time spent waiting for real time to catch up with the VM.
  uint64_t waited_us;
  // Real time the VM fell behind by and did not make up.
  uint64_t dropped_us;
  // Host time spent with the VM paused (e.g. while a menu is open).
  uint64_t paused_us;
  // Host timestamp when the current pause began; valid when is_paused is true.
  uint64_t pause_start_us;
  // Whether the VM is currently paused.
  bool is_paused;

  // Whether adaptive Max speed mode is enabled.
  bool is_max_speed;
  // Current target cycles per PIT tick, in hundredths (400 = 4.77MHz), always
  // a multiple of kPacerSpeedStepX100 in [kPacerMinRatioX100,
  // kPacerMaxRatioX100].
  uint32_t target_x100;
  // Bresenham phase accumulator in [0, kPacerRatioScale) used by
  // PacerRunBatch() to alternate between floor(target) and floor(target) + 1.
  uint32_t phase;
  // Active (non-idle-skipped) CPU cycles accumulated in the current throughput
  // window.
  uint64_t window_cycles;
  // Host busy microseconds accumulated in the current throughput window.
  uint64_t window_busy_us;
  // Retired instruction count at the end of the last batch, for per-batch
  // cycles-per-instruction filtering.
  uint64_t last_instructions;
  // Cumulative idle_skipped_cycles at the end of the last batch, diffed to
  // exclude DOS idle-skipped cycles from throughput measurements.
  uint32_t last_idle_skipped_cycles;
  // Pacing lag from the previous PacerStep() call (0 when ahead of or on real
  // time), used to detect growing lag and block step-ups while behind.
  uint64_t last_lag_us;
} Pacer;

// Initialize pacer at power on (now_us). platform's current ticks, retired
// instructions and idle_skipped_cycles seed the per-batch deltas.
void PacerInit(
    Pacer* pacer, const YPlatformState* platform, uint64_t now_us,
    bool is_max_speed);

// Switch between fixed 4.77MHz (is_max_speed = false) and adaptive Max speed
// (is_max_speed = true). Returning to 4.77MHz resets platform's ratio to
// Y_PLATFORM_CYCLES_PER_PIT_TICK and clears the Max controller state.
void PacerSetMaxSpeed(
    Pacer* pacer, YPlatformState* platform, bool is_max_speed);

// Begin a pause (e.g. opening an in-VM menu) at now_us. No-op if already
// paused.
void PacerPause(Pacer* pacer, uint64_t now_us);

// End a pause at now_us, re-anchoring guest time to real time so the VM does
// not run flat out to catch up a pause it was meant to take, and resetting the
// Max-mode throughput window.
void PacerResume(Pacer* pacer, const YPlatformState* platform, uint64_t now_us);

// Run one batch of emulated cycles (sized to ~10ms of guest time at the
// current clock ratio), updating cycle, guest-cycle and instruction counters.
// If batch_cycles_out is non-NULL, receives the CPU cycles consumed by this
// batch. Returns how the platform stands after the batch.
YPlatformRunStatus PacerRunBatch(
    Pacer* pacer, YPlatformState* platform, uint32_t* batch_cycles_out);

// Step target_x100 up in Max mode when sustained non-idle throughput shows
// headroom and the VM is not lagging real time. Stepping down is driven by
// pacing lag in PacerStep() so slow stretches of any instruction mix
// (including REP MOVSW scrolling and SD I/O) react before lag is dropped.
// Returns true (and fills *change_out if non-NULL) when target_x100 changed.
bool PacerUpdateMaxSpeed(
    Pacer* pacer, const YPlatformState* platform, uint32_t batch_cycles,
    uint64_t batch_busy_us, PacerSpeedChange* change_out);

// Compare guest time against real time now_us, advancing the anchor by whole
// emulated seconds, dropping lag past kPacerMaxLagUs, and stepping Max speed
// down on growing lag or a drop. Writes the wait / drop / speed-change result
// to *result_out if non-NULL.
void PacerStep(
    Pacer* pacer, const YPlatformState* platform, uint64_t now_us,
    PacerStepResult* result_out);

// Record host time actually spent waiting after PacerStep() reported ahead_us.
void PacerAddWaited(Pacer* pacer, uint64_t waited_us);

// Host microseconds elapsed since PacerInit().
uint64_t PacerElapsedUs(const Pacer* pacer, uint64_t now_us);

// Total host microseconds spent paused, including any pause currently open.
uint64_t PacerPausedUs(const Pacer* pacer, uint64_t now_us);

// Host microseconds spent running the VM (elapsed less waited and paused).
uint64_t PacerBusyUs(const Pacer* pacer, uint64_t now_us);

// Guest emulated time since power on, in microseconds.
uint64_t PacerEmulatedUs(const Pacer* pacer);

// Effective CPU clock in Hz: the fractional target in Max mode, or platform's
// current clock in fixed-speed mode.
uint32_t PacerEffectiveCPUHz(
    const Pacer* pacer, const YPlatformState* platform);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_PACING_PACER_H
