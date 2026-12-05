#include "shared/pacing/pacer.h"

#include <stddef.h>
#include <string.h>

static void ResetMaxSpeedWindow(Pacer* pacer, const YPlatformState* platform) {
  pacer->window_cycles = 0;
  pacer->window_busy_us = 0;
  pacer->last_instructions = YCPUNumInstructionsRetired(&platform->cpu);
  pacer->last_idle_skipped_cycles = platform->idle_skipped_cycles;
}

static bool SetMaxSpeedTarget(
    Pacer* pacer, uint32_t new_target_x100, const char* reason,
    uint64_t signal_value, PacerSpeedChange* change_out) {
  if (new_target_x100 < kPacerMinRatioX100) {
    new_target_x100 = kPacerMinRatioX100;
  } else if (new_target_x100 > kPacerMaxRatioX100) {
    new_target_x100 = kPacerMaxRatioX100;
  }
  const uint32_t old_target_x100 = pacer->target_x100;
  if (new_target_x100 == old_target_x100) {
    return false;
  }
  pacer->target_x100 = new_target_x100;
  pacer->phase = 0;
  if (change_out != NULL) {
    change_out->did_change = true;
    change_out->old_target_x100 = old_target_x100;
    change_out->new_target_x100 = new_target_x100;
    change_out->reason = reason;
    change_out->signal = signal_value;
  }
  return true;
}

static void StepMaxSpeedDown(
    Pacer* pacer, const YPlatformState* platform, const char* reason,
    uint64_t lag_us, PacerSpeedChange* change_out) {
  if (!pacer->is_max_speed || pacer->target_x100 <= kPacerMinRatioX100) {
    return;
  }
  const uint32_t reduced =
      pacer->target_x100 > kPacerMinRatioX100 + kPacerLagStepDownX100
          ? pacer->target_x100 - kPacerLagStepDownX100
          : kPacerMinRatioX100;
  SetMaxSpeedTarget(pacer, reduced, reason, lag_us, change_out);
  ResetMaxSpeedWindow(pacer, platform);
}

void PacerInit(
    Pacer* pacer, const YPlatformState* platform, uint64_t now_us,
    bool is_max_speed) {
  memset(pacer, 0, sizeof(*pacer));
  pacer->start_us = now_us;
  pacer->anchor_us = now_us;
  pacer->is_max_speed = is_max_speed;
  pacer->target_x100 = kPacerMinRatioX100;
  pacer->last_ticks = platform->ticks;
  ResetMaxSpeedWindow(pacer, platform);
}

void PacerSetMaxSpeed(
    Pacer* pacer, YPlatformState* platform, bool is_max_speed) {
  pacer->is_max_speed = is_max_speed;
  if (!is_max_speed) {
    YPlatformSetCyclesPerPITTick(platform, Y_PLATFORM_CYCLES_PER_PIT_TICK);
    pacer->target_x100 = kPacerMinRatioX100;
    pacer->phase = 0;
    pacer->last_lag_us = 0;
  }
  ResetMaxSpeedWindow(pacer, platform);
}

void PacerPause(Pacer* pacer, uint64_t now_us) {
  if (pacer->is_paused) {
    return;
  }
  pacer->is_paused = true;
  pacer->pause_start_us = now_us;
}

void PacerResume(
    Pacer* pacer, const YPlatformState* platform, uint64_t now_us) {
  if (pacer->is_paused) {
    if (now_us > pacer->pause_start_us) {
      pacer->paused_us += now_us - pacer->pause_start_us;
    }
    pacer->is_paused = false;
  }
  pacer->anchor_us = now_us;
  pacer->anchor_guest_cycles = pacer->guest_cycles;
  pacer->last_lag_us = 0;
  ResetMaxSpeedWindow(pacer, platform);
}

YPlatformRunStatus PacerRunBatch(
    Pacer* pacer, YPlatformState* platform, uint32_t* batch_cycles_out) {
  // An invalid opcode is not a stop: the 8088 has no invalid opcode exception,
  // so a real one would carry on.
  YPlatformRunStatus status = Y_PLATFORM_RUNNING;
  if (pacer->is_max_speed) {
    const uint32_t base = pacer->target_x100 / kPacerRatioScale;
    const uint32_t frac = pacer->target_x100 % kPacerRatioScale;
    uint32_t desired_ratio = base;
    pacer->phase += frac;
    if (pacer->phase >= kPacerRatioScale) {
      pacer->phase -= kPacerRatioScale;
      ++desired_ratio;
    }
    if (desired_ratio != platform->cycles_per_pit_tick) {
      YPlatformSetCyclesPerPITTick(platform, desired_ratio);
    }
  }
  const uint32_t ratio = platform->cycles_per_pit_tick;
  const uint32_t batch_budget = kPacerPITTicksPerBatch * ratio;
  const uint64_t retired_before = YCPUNumInstructionsRetired(&platform->cpu);
  for (uint32_t remaining = batch_budget; remaining > 0;) {
    const uint32_t batch_start = platform->ticks;
    status = YPlatformRun(platform, remaining);
    const uint32_t consumed = platform->ticks - batch_start;
    remaining -= consumed < remaining ? consumed : remaining;
    if (status != Y_PLATFORM_INVALID) {
      break;
    }
  }
  const uint32_t batch_cycles = (uint32_t)(platform->ticks - pacer->last_ticks);
  pacer->cycles += batch_cycles;
  pacer->last_ticks = platform->ticks;
  pacer->instructions +=
      YCPUNumInstructionsRetired(&platform->cpu) - retired_before;
  const uint64_t scaled =
      (uint64_t)batch_cycles * Y_PLATFORM_CYCLES_PER_PIT_TICK +
      pacer->guest_cycles_rem;
  pacer->guest_cycles += scaled / ratio;
  pacer->guest_cycles_rem = (uint32_t)(scaled % ratio);
  if (batch_cycles_out != NULL) {
    *batch_cycles_out = batch_cycles;
  }
  return status;
}

bool PacerUpdateMaxSpeed(
    Pacer* pacer, const YPlatformState* platform, uint32_t batch_cycles,
    uint64_t batch_busy_us, PacerSpeedChange* change_out) {
  if (change_out != NULL) {
    memset(change_out, 0, sizeof(*change_out));
  }
  if (!pacer->is_max_speed) {
    return false;
  }
  const uint64_t instructions = YCPUNumInstructionsRetired(&platform->cpu);
  const uint64_t batch_instructions = instructions - pacer->last_instructions;
  pacer->last_instructions = instructions;
  const uint32_t skipped_cycles =
      platform->idle_skipped_cycles - pacer->last_idle_skipped_cycles;
  pacer->last_idle_skipped_cycles = platform->idle_skipped_cycles;

  const uint32_t active_cycles =
      batch_cycles > skipped_cycles ? batch_cycles - skipped_cycles : 0;
  // Ignore batches with no active cycles, or batches dominated by HLT waits or
  // bulk REP runs whose throughput does not reflect sustained CPU execution.
  if (active_cycles == 0 || batch_busy_us == 0 ||
      batch_instructions * kPacerMaxCyclesPerBusyInstruction < active_cycles) {
    return false;
  }
  pacer->window_cycles += active_cycles;
  pacer->window_busy_us += batch_busy_us;
  if (pacer->window_busy_us < kPacerSpeedWindowUs) {
    return false;
  }

  // Sustainable cycles per PIT tick, in hundredths (400 = 4.77MHz).
  const uint64_t measured_x100 =
      pacer->window_cycles * kPacerMinRatioX100 * kPacerMicrosecondsPerSecond /
      (pacer->window_busy_us * Y_PLATFORM_CPU_CYCLES_PER_SECOND);
  const uint32_t current = pacer->target_x100;
  bool did_change = false;
  if (pacer->last_lag_us == 0 && measured_x100 >= (uint64_t)current +
                                                      kPacerSpeedStepX100 +
                                                      kPacerSpeedHeadroomX100) {
    const uint64_t quantized =
        ((measured_x100 - kPacerSpeedHeadroomX100) / kPacerSpeedStepX100) *
        kPacerSpeedStepX100;
    const uint32_t target = quantized > kPacerMaxRatioX100
                                ? kPacerMaxRatioX100
                                : (uint32_t)quantized;
    did_change = SetMaxSpeedTarget(
        pacer, target, "throughput", measured_x100, change_out);
  }
  pacer->window_cycles = 0;
  pacer->window_busy_us = 0;
  return did_change;
}

void PacerStep(
    Pacer* pacer, const YPlatformState* platform, uint64_t now_us,
    PacerStepResult* result_out) {
  PacerStepResult result;
  memset(&result, 0, sizeof(result));

  // The anchor moves a whole emulated second at a time, which keeps the
  // product below from overflowing however long the VM runs, and loses
  // nothing to rounding.
  while (pacer->guest_cycles - pacer->anchor_guest_cycles >=
         Y_PLATFORM_CPU_CYCLES_PER_SECOND) {
    pacer->anchor_guest_cycles += Y_PLATFORM_CPU_CYCLES_PER_SECOND;
    pacer->anchor_us += kPacerMicrosecondsPerSecond;
  }
  const uint64_t due_us =
      pacer->anchor_us + (pacer->guest_cycles - pacer->anchor_guest_cycles) *
                             kPacerMicrosecondsPerSecond /
                             Y_PLATFORM_CPU_CYCLES_PER_SECOND;
  if (now_us < due_us) {
    pacer->last_lag_us = 0;
    result.ahead_us = due_us - now_us;
    result.due_us = due_us;
  } else {
    const uint64_t lag_us = now_us - due_us;
    if (lag_us > kPacerMaxLagUs) {
      pacer->dropped_us += lag_us;
      pacer->anchor_us = now_us;
      pacer->anchor_guest_cycles = pacer->guest_cycles;
      pacer->last_lag_us = 0;
      result.dropped_us = lag_us;
      StepMaxSpeedDown(pacer, platform, "drop", lag_us, &result.speed_change);
    } else {
      if (lag_us >= kPacerLagStepDownUs && lag_us >= pacer->last_lag_us) {
        StepMaxSpeedDown(pacer, platform, "lag", lag_us, &result.speed_change);
      }
      pacer->last_lag_us = lag_us;
    }
  }
  if (result_out != NULL) {
    *result_out = result;
  }
}

void PacerAddWaited(Pacer* pacer, uint64_t waited_us) {
  pacer->waited_us += waited_us;
}

uint64_t PacerElapsedUs(const Pacer* pacer, uint64_t now_us) {
  return now_us > pacer->start_us ? now_us - pacer->start_us : 0;
}

uint64_t PacerPausedUs(const Pacer* pacer, uint64_t now_us) {
  const uint64_t active_pause =
      pacer->is_paused && now_us > pacer->pause_start_us
          ? now_us - pacer->pause_start_us
          : 0;
  return pacer->paused_us + active_pause;
}

uint64_t PacerBusyUs(const Pacer* pacer, uint64_t now_us) {
  const uint64_t elapsed_us = PacerElapsedUs(pacer, now_us);
  const uint64_t non_busy_us = pacer->waited_us + PacerPausedUs(pacer, now_us);
  return elapsed_us > non_busy_us ? elapsed_us - non_busy_us : 0;
}

uint64_t PacerEmulatedUs(const Pacer* pacer) {
  return pacer->guest_cycles * kPacerMicrosecondsPerSecond /
         Y_PLATFORM_CPU_CYCLES_PER_SECOND;
}

uint32_t PacerEffectiveCPUHz(
    const Pacer* pacer, const YPlatformState* platform) {
  if (pacer->is_max_speed) {
    return (uint32_t)((uint64_t)Y_PLATFORM_CPU_CYCLES_PER_SECOND *
                      pacer->target_x100 / kPacerMinRatioX100);
  }
  return YPlatformGetCPUCyclesPerSecond(platform);
}
