#include "init.h"

#include <stdio.h>

#include "display.h"
#include "hardware/clocks.h"
#if PICO_RP2040
#include "hardware/structs/ssi.h"
#elif PICO_RP2350
#include "hardware/structs/qmi.h"
#endif
#include "hardware/structs/watchdog.h"
#include "hardware/sync.h"
#include "hardware/vreg.h"
#include "hardware/watchdog.h"
#include "pico/stdlib.h"
#include "psram.h"
#include "runtime_log.h"
#include "sdcard.h"
#include "settings.h"
#include "southbridge.h"
#include "speaker.h"

enum {
  // How long the watchdog waits, across the clock change and during a clock
  // trial, before deciding the chip has hung and rebooting it. Long enough to
  // cover SouthbridgeReadVersion()'s 3s retry while staying under the
  // RP2040's 8.38s watchdog limit.
  kWatchdogTimeoutMs = 6000,
  // How long a non-default clock (300 or 360MHz) stays on trial with the
  // watchdog armed before being considered stable.
  kClockTrialDurationMs = 30 * 1000,
  // Written to g_overclock_marker across a default or build-time clock change,
  // and cleared once it is survived. Any value does, as long as uninitialized
  // RAM is unlikely to hold it.
  kOverclockAttemptMarker = 0x0C10C4ED,
  // Written to g_clock_trial.marker while a non-default runtime clock is
  // active.
  kClockTrialMarker = 0xC10C7A11,
  // Written to g_psram_marker across bringing the PSRAM up, and cleared once
  // it is survived. See StartPsram().
  kPsramAttemptMarker = 0x95A3B007,
  // Written to g_fault_marker by the hard fault handler, for the start after
  // the reboot it makes. See isr_hardfault().
  kFaultMarker = 0xFA017ED0,
  // How long the core voltage is given to settle before the clock is raised.
  kVoltageSettleUs = 10 * 1000,
  // Stock flash SPI divider on both Pico and Pico 2 (boot2 default).
  kStockFlashClkdiv = 2,
  kHzPerKHz = 1000,
};

typedef enum ClockTrialPhase {
  kClockTrialIdle = 0,
  // Across the clock switch itself (watchdog armed).
  kClockTrialSwitching,
  // Across PsramInit() at a non-default clock (watchdog armed).
  kClockTrialPsram,
  // PsramInit() failed at a non-default clock; rebooting to revert.
  kClockTrialPsramFailed,
  // Running inside the trial window (watchdog armed and fed).
  kClockTrialRunning,
  // Trial window passed (watchdog disarmed; a later hard fault still reverts).
  kClockTrialPassed,
} ClockTrialPhase;

typedef struct ClockTrialState {
  uint32_t marker;
  uint32_t clock_khz;
  ClockTrialPhase phase;
} ClockTrialState;

// Deliberately not zeroed at startup: survives watchdog/hard-fault reboots
// but not a power cycle.
// Guards a default or build-time clock switch. See ApplyClock().
static uint32_t __uninitialized_ram(g_overclock_marker);
// Tracks a non-default runtime clock through switching, PSRAM and the trial
// window. See ApplyClock() and CheckPreviousTrial().
static ClockTrialState __uninitialized_ram(g_clock_trial);
// Guards bringing the PSRAM up at the default or stock clock. See StartPsram().
static uint32_t __uninitialized_ram(g_psram_marker);
// Set by the hard fault handler for the start after. See isr_hardfault().
static uint32_t __uninitialized_ram(g_fault_marker);

// Deadline and status pointer for the active trial on this boot.
static absolute_time_t g_trial_deadline;
static InitStatus* g_trial_status;

static const char* const kOverclockNames[] = {
    [kOverclockNotRequested] = "not_requested",
    [kOverclockApplied] = "applied",
    [kOverclockPLLCannot] = "pll_cannot_produce_clock",
    [kOverclockSkippedAfterHang] = "skipped_after_hang",
    [kOverclockReverted] = "reverted",
};

static const char* const kClockRevertNames[] = {
    [kClockRevertNone] = "none",
    [kClockRevertHang] = "clock_switch_hang",
    [kClockRevertPsramFailed] = "psram_failed",
    [kClockRevertHardFault] = "hard_fault",
    [kClockRevertWatchdog] = "watchdog_timeout",
};

static const char* const kClockRevertDescriptions[] = {
    [kClockRevertNone] = "",
    [kClockRevertHang] = "clock switch hung",
    [kClockRevertPsramFailed] = "PSRAM test failed",
    [kClockRevertHardFault] = "crashed",
    [kClockRevertWatchdog] = "hung during trial",
};

const char* InitOverclockName(OverclockResult overclock) {
  return kOverclockNames[overclock];
}

const char* InitClockRevertName(ClockRevertReason reason) {
  return kClockRevertNames[reason];
}

void InitFormatClockRevert(
    const InitStatus* status, char* buffer, size_t size) {
  snprintf(
      buffer, size, "Reverted clock from %uMHz to %s: %s",
      (unsigned)(status->reverted_from_khz / kHzPerKHz),
      SettingsSystemClockLabel(kSystemClockDefault),
      kClockRevertDescriptions[status->clock_revert]);
}

void InitFormatKeyboardVersion(
    const InitStatus* status, char* buffer, size_t size) {
  if (!status->did_southbridge_answer) {
    snprintf(buffer, size, "not answering");
  } else if (status->southbridge_version == 0) {
    snprintf(buffer, size, "older than v1.6");
  } else {
    snprintf(
        buffer, size, "v%X.%X", status->southbridge_version >> 4,
        status->southbridge_version & 0xF);
  }
}

// Smallest even flash SPI divider keeping the flash clock at or below its
// stock rate (62.5MHz on RP2040, 75MHz on RP2350).
static uint32_t FlashClkdivForKHz(uint32_t khz) {
#if PICO_RP2350
  const uint32_t max_flash_khz = 75000;
#else
  const uint32_t max_flash_khz = 62500;
#endif
  uint32_t clkdiv = kStockFlashClkdiv;
  while (khz > clkdiv * max_flash_khz) {
    clkdiv += 2;
  }
  return clkdiv;
}

// Core voltage for a target clock: 1.20V for 250 and 300MHz, 1.30V above
// 300MHz (360MHz held at 1.25V on both boards; 1.30V leaves 50mV margin).
static enum vreg_voltage VoltageForClockKHz(uint32_t khz) {
  if (khz > 300000) {
    return VREG_VOLTAGE_1_30;
  }
  if (khz > SYS_CLK_HZ / kHzPerKHz) {
    return VREG_VOLTAGE_1_20;
  }
  return VREG_VOLTAGE_DEFAULT;
}

// Change the XIP flash SPI clock divider from SRAM with interrupts disabled
// and core 1 not yet running, so no XIP fetch occurs while SSI/QMI is
// updated. Kept out of line so it is never inlined into a flash caller.
static __noinline void __not_in_flash_func(SetFlashClkdiv)(uint32_t clkdiv) {
  const uint32_t interrupts = save_and_disable_interrupts();
  __dsb();
  __isb();
#if PICO_RP2040
  while (ssi_hw->sr & SSI_SR_BUSY_BITS) {
  }
  ssi_hw->ssienr = 0;
  ssi_hw->baudr = clkdiv;
  ssi_hw->ssienr = 1;
#elif PICO_RP2350
  while (qmi_hw->direct_csr & QMI_DIRECT_CSR_BUSY_BITS) {
  }
  qmi_hw->m[0].timing = (qmi_hw->m[0].timing & ~QMI_M0_TIMING_CLKDIV_BITS) |
                        (clkdiv << QMI_M0_TIMING_CLKDIV_LSB);
#endif
  __dsb();
  __isb();
  restore_interrupts(interrupts);
}

// Raise the system clock to target_khz, after USB is up and with the watchdog
// armed. When is_trial is true (a non-default runtime clock), the watchdog
// stays armed and g_clock_trial tracks progress through StartPsram() and the
// 30-second trial window. Otherwise g_overclock_marker guards only the clock
// switch itself and the watchdog is disarmed once survived.
//
// The watchdog is disarmed once a trial passes (or immediately at 250MHz), and
// while armed during a trial InitClockTrialTick() stops feeding it if
// watchdog_hw->scratch[4] is cleared by watchdog_reboot() (used by
// picotool reboot -f), so picotool resets always work.
static OverclockResult ApplyClock(uint32_t target_khz, bool is_trial) {
  if (!is_trial) {
    if (g_overclock_marker == kOverclockAttemptMarker) {
      g_overclock_marker = 0;
      return kOverclockSkippedAfterHang;
    }
    g_overclock_marker = kOverclockAttemptMarker;
  } else {
    g_clock_trial.clock_khz = target_khz;
    g_clock_trial.phase = kClockTrialSwitching;
    g_clock_trial.marker = kClockTrialMarker;
  }

  watchdog_enable(kWatchdogTimeoutMs, true);
  SetFlashClkdiv(FlashClkdivForKHz(target_khz));
  vreg_set_voltage(VoltageForClockKHz(target_khz));
  busy_wait_us(kVoltageSettleUs);
  const bool was_applied = set_sys_clock_khz(target_khz, false);
  if (!was_applied) {
    SetFlashClkdiv(kStockFlashClkdiv);
    watchdog_disable();
    g_overclock_marker = 0;
    g_clock_trial.marker = 0;
    return kOverclockPLLCannot;
  }

  if (!is_trial) {
    watchdog_disable();
    g_overclock_marker = 0;
  } else {
    g_clock_trial.phase = kClockTrialPsram;
    watchdog_update();
  }
  return kOverclockApplied;
}

// Save the default 250MHz clock back to yax86/yax86.cfg after a trial failed.
// Called at stock clock before raising to 250MHz, and kept out of line so its
// problem buffer stays off core 0's stack.
static __noinline void SaveRevertedClock(void) {
  char problem[kConfigFileProblemLength + 1];
  if (!SettingsSaveSystemClock(NULL, kSystemClockDefault, problem)) {
    SYSTEM_WARN("clock_revert_save_failed", Y_LOG_STRING("problem", problem));
  }
}

// Bring the PSRAM up with the watchdog armed. On a trial clock, a failure
// marks kClockTrialPsramFailed and reboots immediately so the next boot
// cleanly reverts to 250MHz. Otherwise g_psram_marker guards against an
// unforeseen hang, leaving PSRAM off on the start after.
static void StartPsram(bool is_trial, InitStatus* status) {
  if (is_trial) {
    watchdog_update();
    if (!PsramInit(false)) {
      g_clock_trial.phase = kClockTrialPsramFailed;
      watchdog_reboot(0, 0, 0);
      for (;;) {
        tight_loop_contents();
      }
    }
    g_clock_trial.phase = kClockTrialRunning;
    g_trial_deadline = make_timeout_time_ms(kClockTrialDurationMs);
    g_trial_status = status;
    status->is_clock_on_trial = true;
    watchdog_update();
    return;
  }

  if (g_psram_marker == kPsramAttemptMarker) {
    g_psram_marker = 0;
    PsramInit(true);
    return;
  }
  g_psram_marker = kPsramAttemptMarker;
  watchdog_enable(kWatchdogTimeoutMs, true);
  PsramInit(false);
  watchdog_disable();
  g_psram_marker = 0;
}

static void FeedTrialWatchdog(void) {
  if (g_clock_trial.marker == kClockTrialMarker &&
      g_clock_trial.phase == kClockTrialRunning &&
      watchdog_hw->scratch[4] != 0) {
    watchdog_update();
  }
}

void InitClockTrialTick(void) {
  if (g_clock_trial.marker != kClockTrialMarker ||
      g_clock_trial.phase != kClockTrialRunning) {
    return;
  }
  // picotool reboot -f calls watchdog_reboot(), which clears scratch[4] to 0
  // and shortens the countdown to 100ms. Do not reload the watchdog while a
  // reboot is pending.
  if (watchdog_hw->scratch[4] == 0) {
    return;
  }
  if (time_reached(g_trial_deadline)) {
    watchdog_disable();
    g_clock_trial.phase = kClockTrialPassed;
    if (g_trial_status != NULL) {
      g_trial_status->is_clock_on_trial = false;
    }
    SYSTEM_INFO(
        "clock_trial_passed",
        Y_LOG_UINT("sys_clk_khz", g_clock_trial.clock_khz));
    return;
  }
  watchdog_update();
}

void InitPrepareForReboot(void) {
  if (g_clock_trial.marker == kClockTrialMarker &&
      g_clock_trial.phase == kClockTrialRunning) {
    watchdog_disable();
  }
  g_clock_trial.marker = 0;
}

// A hard fault, on either core, reboots the board rather than leaving it hung
// with nothing on USB. On a non-default clock the start after reverts the
// clock to 250MHz; at 250MHz or stock it runs without paging (InitStatus says
// so, and emulator.c's ConfigureGuestRAM() leaves paging off). Replaces the
// SDK's handler, a breakpoint, which halts.
void isr_hardfault(void) {
  g_fault_marker = kFaultMarker;
  watchdog_reboot(0, 0, 0);
  for (;;) {
  }
}

// Decide whether the previous boot failed a non-default clock trial.
static ClockRevertReason CheckPreviousTrial(
    const ClockTrialState* prev, bool was_hard_fault,
    bool was_watchdog_timeout) {
  if (prev->phase == kClockTrialPsramFailed) {
    return kClockRevertPsramFailed;
  }
  if (was_hard_fault) {
    return kClockRevertHardFault;
  }
  if (was_watchdog_timeout) {
    if (prev->phase == kClockTrialSwitching) {
      return kClockRevertHang;
    }
    if (prev->phase == kClockTrialPsram) {
      return kClockRevertPsramFailed;
    }
    if (prev->phase == kClockTrialRunning) {
      return kClockRevertWatchdog;
    }
  }
  return kClockRevertNone;
}

// Kept out of line, so that what only initializing needs is off core 0's
// stack while the modes run.
__noinline void InitSystem(InitStatus* status) {
  // Capture and clear reset-surviving markers before anything can fault again.
  const bool was_hard_fault = g_fault_marker == kFaultMarker;
  g_fault_marker = 0;
  const bool was_watchdog_timeout = watchdog_enable_caused_reboot();
  ClockTrialState prev_trial = {0};
  const bool had_trial = g_clock_trial.marker == kClockTrialMarker;
  if (had_trial) {
    prev_trial = g_clock_trial;
    g_clock_trial.marker = 0;
  }

  stdio_init_all();
  RuntimeLogInit();

  const ClockRevertReason revert_reason =
      had_trial ? CheckPreviousTrial(
                      &prev_trial, was_hard_fault, was_watchdog_timeout)
                : kClockRevertNone;

  uint32_t target_khz = 0;
  bool is_trial = false;
  if (revert_reason != kClockRevertNone) {
    status->clock_revert = revert_reason;
    status->reverted_from_khz = prev_trial.clock_khz;
    // Clear g_psram_marker so PSRAM gets a fresh start at 250MHz.
    g_psram_marker = 0;
    SaveRevertedClock();
    target_khz = SettingsSystemClockKHz(kSystemClockDefault);
    SYSTEM_WARN(
        "clock_reverted", Y_LOG_UINT("from_khz", status->reverted_from_khz),
        Y_LOG_UINT("to_khz", target_khz),
        Y_LOG_STRING("reason", InitClockRevertName(revert_reason)));
  } else {
    status->is_after_fault = was_hard_fault;
#ifdef YAX86_PICOCALC_SYS_CLK_KHZ
    target_khz = YAX86_PICOCALC_SYS_CLK_KHZ;
#else
    const SystemClock chosen = SettingsReadSystemClock();
    target_khz = SettingsSystemClockKHz(chosen);
    is_trial = chosen != kSystemClockDefault;
#endif
  }

  if (target_khz > 0) {
    // Before peripherals are brought up, since each works out its clock
    // divider when it is: the LCD's, on core 1, from the system clock, and the
    // keyboard controller's I2C from the peripheral clock, which the overclock
    // moves to the 48MHz USB PLL. The SD card, if already mounted to read
    // yax86.cfg, updates its SPI divider right after.
    const OverclockResult result = ApplyClock(target_khz, is_trial);
    status->overclock =
        (revert_reason != kClockRevertNone && result == kOverclockApplied)
            ? kOverclockReverted
            : result;
    SdcardUpdateClock();
  }

  // After the clock, which it divides for its own.
  StartPsram(is_trial && status->overclock == kOverclockApplied, status);

  FeedTrialWatchdog();
  status->lcd_spi_hz = DisplayStart();
  FeedTrialWatchdog();
  SouthbridgeInit();
  SpeakerInit();
  FeedTrialWatchdog();
  status->did_southbridge_answer =
      SouthbridgeReadVersion(&status->southbridge_version);
  FeedTrialWatchdog();
}
