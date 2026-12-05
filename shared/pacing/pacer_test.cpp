#include "shared/pacing/pacer.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <vector>

namespace {

void AddRetiredInstructions(YCPUState* cpu, uint64_t count) {
  const uint64_t total = YCPUNumInstructionsRetired(cpu) + count;
  cpu->num_instructions_retired_low = static_cast<uint32_t>(total);
  cpu->num_instructions_retired_high = static_cast<uint32_t>(total >> 32);
}

// Minimal YPlatformState backed by 64KB of RAM and 16KB of VRAM, with a loop
// of NOPs at the reset vector (or wherever CS:IP is aimed) so PacerRunBatch()
// can be tested against real core execution.
struct TestMachine {
  std::vector<uint8_t> ram;
  std::vector<uint8_t> vram;
  YPlatformState platform;

  TestMachine()
      : ram(Y_PLATFORM_MIN_CONVENTIONAL_MEMORY_SIZE, 0x90),
        vram(Y_VIDEO_CGA_VRAM_SIZE, 0),
        platform{} {
    platform.config.direct_memory = ram.data();
    platform.config.direct_memory_size = static_cast<uint32_t>(ram.size());
    platform.config.vram = vram.data();
    platform.config.video_adapter = Y_VIDEO_ADAPTER_CGA;
    EXPECT_TRUE(YPlatformInit(&platform));
    // Point CS:IP at a tight JMP $-2 / NOP sled in RAM: 0x90 (NOP), 0xEB 0xFD
    // (JMP -3 back to 0x0000).
    ram[0] = 0x90;
    ram[1] = 0x90;
    ram[2] = 0xEB;
    ram[3] = 0xFC;
    platform.cpu.registers[Y_CPU_CS] = 0x0000;
    platform.cpu.registers[Y_CPU_IP] = 0x0000;
  }
};

TEST(PacerTest, WaitsWhenAheadOfRealTime) {
  YPlatformState platform = {};
  Pacer pacer;
  PacerInit(&pacer, &platform, /*now_us=*/1000, /*is_max_speed=*/false);

  // Advance guest time by exactly 1 emulated second.
  pacer.guest_cycles = Y_PLATFORM_CPU_CYCLES_PER_SECOND;

  PacerStepResult result;
  PacerStep(&pacer, &platform, /*now_us=*/251000, &result);
  EXPECT_EQ(result.due_us, 1001000u);
  EXPECT_EQ(result.ahead_us, 750000u);
  EXPECT_EQ(result.dropped_us, 0u);
  EXPECT_FALSE(result.speed_change.did_change);
  // Anchor moved forward by 1 whole emulated second.
  EXPECT_EQ(pacer.anchor_guest_cycles, Y_PLATFORM_CPU_CYCLES_PER_SECOND);
  EXPECT_EQ(pacer.anchor_us, 1001000u);

  PacerAddWaited(&pacer, result.ahead_us);
  EXPECT_EQ(pacer.waited_us, 750000u);
  EXPECT_EQ(PacerElapsedUs(&pacer, 1001000), 1000000u);
  EXPECT_EQ(PacerBusyUs(&pacer, 1001000), 250000u);
  EXPECT_EQ(PacerEmulatedUs(&pacer), 1000000u);
}

TEST(PacerTest, KeepsSmallLagAndDropsLagPastMax) {
  YPlatformState platform = {};
  Pacer pacer;
  PacerInit(&pacer, &platform, /*now_us=*/0, /*is_max_speed=*/false);

  // 10ms of guest time.
  pacer.guest_cycles = Y_PLATFORM_CPU_CYCLES_PER_SECOND / 100;
  const uint64_t expected_due = pacer.guest_cycles *
                                kPacerMicrosecondsPerSecond /
                                Y_PLATFORM_CPU_CYCLES_PER_SECOND;

  // Lag of 50ms (< 100ms): kept, not dropped, anchor unchanged.
  PacerStepResult result;
  PacerStep(&pacer, &platform, expected_due + 50000, &result);
  EXPECT_EQ(result.ahead_us, 0u);
  EXPECT_EQ(result.dropped_us, 0u);
  EXPECT_EQ(pacer.dropped_us, 0u);
  EXPECT_EQ(pacer.anchor_us, 0u);

  // Lag of 150ms (> 100ms): dropped and re-anchored to now_us.
  const uint64_t late_now = expected_due + 150000;
  PacerStep(&pacer, &platform, late_now, &result);
  EXPECT_EQ(result.ahead_us, 0u);
  EXPECT_EQ(result.dropped_us, 150000u);
  EXPECT_EQ(pacer.dropped_us, 150000u);
  EXPECT_EQ(pacer.anchor_us, late_now);
  EXPECT_EQ(pacer.anchor_guest_cycles, pacer.guest_cycles);
}

TEST(PacerTest, PauseAndResumeReanchorsWithoutCatchup) {
  YPlatformState platform = {};
  Pacer pacer;
  PacerInit(&pacer, &platform, /*now_us=*/10000, /*is_max_speed=*/false);
  pacer.guest_cycles = Y_PLATFORM_CPU_CYCLES_PER_SECOND / 10;

  PacerPause(&pacer, 110000);
  // While paused, PacerPausedUs includes the open pause.
  EXPECT_EQ(PacerPausedUs(&pacer, 610000), 500000u);
  EXPECT_EQ(PacerBusyUs(&pacer, 610000), 100000u);

  // Second pause call is a no-op.
  PacerPause(&pacer, 999999);
  EXPECT_EQ(pacer.pause_start_us, 110000u);

  PacerResume(&pacer, &platform, 1110000);
  EXPECT_FALSE(pacer.is_paused);
  EXPECT_EQ(PacerPausedUs(&pacer, 1210000), 1000000u);
  EXPECT_EQ(pacer.anchor_us, 1110000u);
  EXPECT_EQ(pacer.anchor_guest_cycles, pacer.guest_cycles);

  // Immediately after resume there is no lag to drop or catch up.
  PacerStepResult result;
  PacerStep(&pacer, &platform, 1110000, &result);
  EXPECT_EQ(result.ahead_us, 0u);
  EXPECT_EQ(result.dropped_us, 0u);
  EXPECT_EQ(pacer.dropped_us, 0u);
}

TEST(PacerTest, MaxSpeedStepsUpOnSustainedThroughputAndDownOnLagAndDrop) {
  YPlatformState platform = {};
  platform.cycles_per_pit_tick = Y_PLATFORM_CYCLES_PER_PIT_TICK;

  Pacer pacer;
  PacerInit(&pacer, &platform, /*now_us=*/0, /*is_max_speed=*/true);
  EXPECT_EQ(pacer.target_x100, static_cast<uint32_t>(kPacerMinRatioX100));

  // Feed 250ms of host busy time running at ~2x 4.77MHz (ratio ~800).
  // 2 * 4,772,727 * 0.25 = 2,386,364 active cycles in 250,000 us.
  const uint32_t cycles = 2386364;
  AddRetiredInstructions(&platform.cpu, cycles / 8);

  PacerSpeedChange change;
  EXPECT_TRUE(PacerUpdateMaxSpeed(
      &pacer, &platform, cycles, kPacerSpeedWindowUs, &change));
  EXPECT_TRUE(change.did_change);
  EXPECT_EQ(change.old_target_x100, 400u);
  // measured_x100 = 800; minus 20 headroom = 780; quantized to 25 = 775.
  EXPECT_EQ(change.new_target_x100, 775u);
  EXPECT_STREQ(change.reason, "throughput");
  EXPECT_EQ(pacer.target_x100, 775u);
  EXPECT_EQ(
      PacerEffectiveCPUHz(&pacer, &platform),
      static_cast<uint32_t>(
          static_cast<uint64_t>(Y_PLATFORM_CPU_CYCLES_PER_SECOND) * 775 / 400));

  // Lag of 15ms (>= last_lag_us == 0) steps target down by 50 -> 725.
  PacerStepResult step;
  PacerStep(&pacer, &platform, kPacerLagStepDownUs, &step);
  EXPECT_TRUE(step.speed_change.did_change);
  EXPECT_EQ(step.speed_change.old_target_x100, 775u);
  EXPECT_EQ(step.speed_change.new_target_x100, 725u);
  EXPECT_STREQ(step.speed_change.reason, "lag");
  EXPECT_EQ(pacer.target_x100, 725u);

  // Shrinking lag (14ms < 15ms) does not step down again.
  PacerStep(&pacer, &platform, kPacerLagStepDownUs - 1000, &step);
  EXPECT_FALSE(step.speed_change.did_change);
  EXPECT_EQ(pacer.target_x100, 725u);

  // Lag > 100ms drops time and steps down by 50 -> 675.
  PacerStep(&pacer, &platform, kPacerMaxLagUs + 5000, &step);
  EXPECT_EQ(step.dropped_us, kPacerMaxLagUs + 5000);
  EXPECT_TRUE(step.speed_change.did_change);
  EXPECT_EQ(step.speed_change.old_target_x100, 725u);
  EXPECT_EQ(step.speed_change.new_target_x100, 675u);
  EXPECT_STREQ(step.speed_change.reason, "drop");
  EXPECT_EQ(pacer.target_x100, 675u);

  // Switching back to 1x resets platform ratio and controller target.
  platform.cycles_per_pit_tick = 7;
  PacerSetMaxSpeed(&pacer, &platform, false);
  EXPECT_FALSE(pacer.is_max_speed);
  EXPECT_EQ(
      platform.cycles_per_pit_tick,
      static_cast<uint32_t>(Y_PLATFORM_CYCLES_PER_PIT_TICK));
  EXPECT_EQ(pacer.target_x100, static_cast<uint32_t>(kPacerMinRatioX100));
}

TEST(PacerTest, MaxSpeedIgnoresIdleAndHighCpiBatches) {
  YPlatformState platform = {};
  platform.cycles_per_pit_tick = Y_PLATFORM_CYCLES_PER_PIT_TICK;

  Pacer pacer;
  PacerInit(&pacer, &platform, /*now_us=*/0, /*is_max_speed=*/true);

  // Batch where all cycles were idle-skipped: ignored.
  platform.idle_skipped_cycles += 1000000;
  AddRetiredInstructions(&platform.cpu, 100000);
  PacerSpeedChange change;
  EXPECT_FALSE(PacerUpdateMaxSpeed(
      &pacer, &platform, 1000000, kPacerSpeedWindowUs, &change));
  EXPECT_EQ(pacer.target_x100, 400u);

  // Batch dominated by HLT/bulk REP (>64 active cycles/instruction): ignored.
  AddRetiredInstructions(&platform.cpu, 10);
  EXPECT_FALSE(PacerUpdateMaxSpeed(
      &pacer, &platform, 2000000, kPacerSpeedWindowUs, &change));
  EXPECT_EQ(pacer.target_x100, 400u);
}

TEST(PacerTest, RunBatchAndBresenhamFractionalRatios) {
  TestMachine machine;
  Pacer pacer;
  PacerInit(&pacer, &machine.platform, /*now_us=*/0, /*is_max_speed=*/true);
  // Set fractional target 4.25 -> 1 in 4 batches runs at ratio 5, 3 at ratio 4.
  pacer.target_x100 = 425;

  int ratio4_count = 0;
  int ratio5_count = 0;
  for (int i = 0; i < 4; ++i) {
    uint32_t batch_cycles = 0;
    EXPECT_EQ(
        PacerRunBatch(&pacer, &machine.platform, &batch_cycles),
        Y_PLATFORM_RUNNING);
    EXPECT_GT(batch_cycles, 0u);
    if (machine.platform.cycles_per_pit_tick == 4) {
      ++ratio4_count;
    } else if (machine.platform.cycles_per_pit_tick == 5) {
      ++ratio5_count;
    }
  }
  EXPECT_EQ(ratio4_count, 3);
  EXPECT_EQ(ratio5_count, 1);
  EXPECT_EQ(
      pacer.instructions, YCPUNumInstructionsRetired(&machine.platform.cpu));
  EXPECT_GT(pacer.instructions, 0u);
  // Total CPU cycles > 4.77MHz-equivalent guest cycles because one batch ran at
  // ratio 5.
  EXPECT_GT(pacer.cycles, pacer.guest_cycles);
}

}  // namespace
