#include <vector>

#include "cpu.h"
#include "gtest/gtest.h"

namespace {

constexpr uint32_t kMemorySize = 0x10000;
// A non-power-of-two pool size paired with a power-of-two index, large enough
// that nothing these tests run collides.
constexpr uint32_t kNumCacheEntries = 48;
constexpr uint32_t kNumCacheIndexEntries = 64;

constexpr uint16_t kProgramAddress = 0x0100;
// Where an interrupt handler is put, well clear of the program.
constexpr uint16_t kHandlerAddress = 0x0400;

enum : uint8_t {
  kOpNop = 0x90,
  kOpHlt = 0xF4,
  // INC AX, so that a run's progress is visible in a register as well as in
  // the retired count.
  kOpIncAx = 0x40,
  // IN AL, imm8
  kOpInAlImm8 = 0xE4,
  // OUT imm8, AL
  kOpOutImm8Al = 0xE6,
  // INT 3
  kOpInt3 = 0xCC,
  // IRET
  kOpIret = 0xCF,
  // JMP rel8
  kOpJmpRel8 = 0xEB,
  // POPF
  kOpPopf = 0x9D,
  // PUSH imm16 is not an 8088 instruction, so a flags word is pushed with MOV
  // AX, imm16 / PUSH AX instead.
  kOpMovAxImm16 = 0xB8,
  kOpPushAx = 0x50,
  // Group 3 with /6 is DIV r/m8; the ModR/M below selects DIV BL.
  kOpGroup3Byte = 0xF6,
  kModRmDivBl = 0xF3,
  // Group 4 holds only INC and DEC, so /2 names nothing. The encoding decodes
  // cleanly and is rejected by its handler, which is the one way an
  // instruction fails to execute after a successful fetch.
  kOpGroup4Byte = 0xFE,
  kModRmInvalidGroup4 = 0xD0,
};

// These pin down what ends a run, since every one of them is a point at which
// the emulation would otherwise diverge - an interrupt delivered late, a
// device serviced late, a trap not taken.
//
// Everything here drives YCPUTick() directly with a budget set by hand, as
// YPlatformRun() does. A run is only ever entered from the decode cache, so
// each test warms it first.
class InstructionsPerTickTest : public ::testing::Test {
 protected:
  void SetUp() override {
    memory_.assign(kMemorySize, 0);
    cpu_ = YCPUState{};
    cpu_.config.context = this;
    cpu_.config.read_memory_byte = TestReadMemoryByte;
    cpu_.config.write_memory_byte = TestWriteMemoryByte;
    cpu_.config.get_instruction_fetch_window = GetInstructionFetchWindow;
    cpu_.config.acknowledge_interrupt = AcknowledgeInterrupt;
    cpu_.config.interrupt_request_hint = &interrupt_requested_;
    cpu_.config.decode_cache = cache_;
    cpu_.config.decode_cache_index = cache_index_;
    cpu_.config.decode_cache_num_entries = kNumCacheEntries;
    cpu_.config.decode_cache_index_num_entries = kNumCacheIndexEntries;
    YCPUInit(&cpu_);
    YCPUSetDirectDataWindow(&cpu_, memory_.data(), kMemorySize);
    cpu_.registers[Y_CPU_CS] = 0;
    cpu_.registers[Y_CPU_DS] = 0;
    cpu_.registers[Y_CPU_SS] = 0;
    cpu_.registers[Y_CPU_SP] = 0xFFFE;
    cpu_.registers[Y_CPU_IP] = kProgramAddress;
  }

  void Load(uint16_t address, const std::vector<uint8_t>& bytes) {
    for (size_t i = 0; i < bytes.size(); ++i) {
      YCPUNotifyMemoryWrite(&cpu_, address + i);
      memory_[address + i] = bytes[i];
    }
  }

  // Puts every instruction of the program into the decode cache, which is
  // where a run takes everything after its first. A budget of zero runs one
  // instruction per tick however warm the cache gets.
  void WarmCache(int num_instructions) {
    for (int i = 0; i < num_instructions; ++i) {
      ASSERT_NE(YCPUTick(&cpu_, 0), Y_CPU_TICK_INVALID);
    }
    Reset();
  }

  // Puts the CPU back at the start of the program with its registers clear,
  // leaving the decode cache as it is.
  void Reset() {
    cpu_.registers[Y_CPU_IP] = kProgramAddress;
    cpu_.registers[Y_CPU_AX] = 0;
    cpu_.registers[Y_CPU_SP] = 0xFFFE;
    cpu_.is_halted = false;
    cpu_.flags = Y_CPU_INITIAL_FLAGS;
    cpu_.num_instructions_retired_low = 0;
    cpu_.num_instructions_retired_high = 0;
  }

  // Runs one tick with a budget too large to be what ends the run, and returns
  // how many instructions it retired.
  uint64_t RunOneTick() {
    const uint64_t before = YCPUNumInstructionsRetired(&cpu_);
    YCPUTick(&cpu_, UINT16_MAX);
    return YCPUNumInstructionsRetired(&cpu_) - before;
  }

  static uint8_t TestReadMemoryByte(YCPUState* cpu, uint32_t address) {
    InstructionsPerTickTest* self =
        static_cast<InstructionsPerTickTest*>(cpu->config.context);
    return address < kMemorySize ? self->memory_[address] : 0xFF;
  }

  static void TestWriteMemoryByte(
      YCPUState* cpu, uint32_t address, uint8_t value) {
    InstructionsPerTickTest* self =
        static_cast<InstructionsPerTickTest*>(cpu->config.context);
    if (address < kMemorySize) {
      self->memory_[address] = value;
    }
  }

  static void GetInstructionFetchWindow(YCPUState* cpu, uint32_t address) {
    InstructionsPerTickTest* self =
        static_cast<InstructionsPerTickTest*>(cpu->config.context);
    if (address >= kMemorySize) {
      cpu->instruction_fetch_window.data = nullptr;
      return;
    }
    cpu->instruction_fetch_window.data = self->memory_.data();
    cpu->instruction_fetch_window.start = 0;
    cpu->instruction_fetch_window.end = kMemorySize;
  }

  static bool AcknowledgeInterrupt(YCPUState* cpu, uint8_t* vector) {
    InstructionsPerTickTest* self =
        static_cast<InstructionsPerTickTest*>(cpu->config.context);
    if (!self->interrupt_requested_) {
      return false;
    }
    self->interrupt_requested_ = false;
    ++self->interrupts_acknowledged_;
    *vector = 0x08;
    return true;
  }

  std::vector<uint8_t> memory_;
  YCPUState cpu_ = {};
  YCPUDecodeCacheEntry cache_[kNumCacheEntries] = {};
  uint16_t cache_index_[kNumCacheIndexEntries] = {};
  bool interrupt_requested_ = false;
  int interrupts_acknowledged_ = 0;
};

TEST_F(InstructionsPerTickTest, ARunRetiresSeveralInstructionsInOneTick) {
  Load(kProgramAddress, {kOpIncAx, kOpIncAx, kOpIncAx, kOpHlt});
  WarmCache(3);

  // The block holds all three INC AX instructions plus the trailing HLT, which
  // stops the run after executing.
  EXPECT_EQ(RunOneTick(), 4u);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX], 3u);
  EXPECT_EQ(cpu_.registers[Y_CPU_IP], kProgramAddress + 4);
  EXPECT_TRUE(cpu_.is_halted);
}

// The carry into the high half is unreachable in any run a test could make -
// it happens once every 2^32 instructions - so the count is started just below
// the boundary instead of being driven up to it.
TEST_F(InstructionsPerTickTest, TheRetiredCountCarriesIntoItsHighHalf) {
  Load(kProgramAddress, {kOpIncAx, kOpIncAx, kOpHlt});
  WarmCache(2);
  cpu_.num_instructions_retired_low = UINT32_MAX;

  EXPECT_EQ(RunOneTick(), 3u);
  EXPECT_EQ(YCPUNumInstructionsRetired(&cpu_), (uint64_t)UINT32_MAX + 3u);
  EXPECT_EQ(cpu_.num_instructions_retired_high, 1u);
}

// A run that cannot finish still retired everything up to the instruction that
// stopped it, and the instruction that stopped it retired nothing - it is
// reported rather than run. Nothing else here leaves a run part way through.
TEST_F(
    InstructionsPerTickTest, ARunKeepsWhatItRetiredBeforeAnInvalidInstruction) {
  Load(
      kProgramAddress,
      {kOpIncAx, kOpIncAx, kOpGroup4Byte, kModRmInvalidGroup4, kOpHlt});
  // WarmCache() insists every tick succeeds, which this program cannot do.
  // The decode is what fills the cache, and this instruction decodes.
  for (int i = 0; i < 3; ++i) {
    YCPUTick(&cpu_, 0);
  }
  Reset();

  EXPECT_EQ(YCPUTick(&cpu_, UINT16_MAX), Y_CPU_TICK_INVALID);
  EXPECT_EQ(YCPUNumInstructionsRetired(&cpu_), 2u);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX], 2u);
}

// The bound is on the tick rather than on the budget: there are twice as many
// cached instructions here as a run may take, and cycles to spare for all of
// them.
TEST_F(InstructionsPerTickTest, ARunIsBoundedToAMaximumNumberOfInstructions) {
  const int available = 2 * Y_CPU_MAX_INSTRUCTIONS_PER_TICK;
  std::vector<uint8_t> program(available, kOpIncAx);
  program.push_back(kOpHlt);
  Load(kProgramAddress, program);
  WarmCache(available);

  EXPECT_EQ(RunOneTick(), (uint64_t)Y_CPU_MAX_INSTRUCTIONS_PER_TICK);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX], Y_CPU_MAX_INSTRUCTIONS_PER_TICK);
}

// On a cold cache, decoding a block fills consecutive slots so the run can
// execute straight through the block in one tick instead of stopping after one
// instruction.
TEST_F(InstructionsPerTickTest, AColdCacheDecodesAndRunsABlockInOneTick) {
  Load(kProgramAddress, {kOpIncAx, kOpIncAx, kOpIncAx, kOpHlt});

  EXPECT_EQ(RunOneTick(), 4u);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX], 3u);
  EXPECT_TRUE(cpu_.is_halted);
}

TEST_F(InstructionsPerTickTest, NoDecodeCacheRunsOneInstructionPerTick) {
  Load(kProgramAddress, {kOpIncAx, kOpIncAx, kOpIncAx, kOpHlt});
  WarmCache(3);
  // A host that supplies no cache runs one instruction per tick.
  cpu_.decode_cache = nullptr;

  EXPECT_EQ(RunOneTick(), 1u);
}

// Zero is what a host that has not asked for runs passes.
TEST_F(InstructionsPerTickTest, NoBudgetRunsOneInstructionPerTick) {
  Load(kProgramAddress, {kOpIncAx, kOpIncAx, kOpIncAx, kOpHlt});
  WarmCache(3);

  const uint64_t before = YCPUNumInstructionsRetired(&cpu_);
  YCPUTick(&cpu_, 0);
  EXPECT_EQ(YCPUNumInstructionsRetired(&cpu_) - before, 1u);
}

// A run stops where the host would have taken control back anyway, which is
// what keeps a device from being serviced late.
TEST_F(InstructionsPerTickTest, ARunStopsAtTheBudget) {
  Load(kProgramAddress, {kOpIncAx, kOpIncAx, kOpIncAx, kOpIncAx, kOpHlt});
  WarmCache(4);

  // What one of these instructions costs, measured rather than assumed.
  YCPUTick(&cpu_, 0);
  const uint16_t one_instruction = cpu_.cycles_this_tick;
  ASSERT_GT(one_instruction, 0);
  Reset();

  // Two instructions' worth of budget is spent by two instructions, so the
  // third does not start.
  YCPUTick(&cpu_, (uint16_t)(2 * one_instruction));
  EXPECT_EQ(YCPUNumInstructionsRetired(&cpu_), 2u);
  EXPECT_EQ(cpu_.cycles_this_tick, 2 * one_instruction);
}

// HLT stops the CPU until an interrupt arrives. The test that skips execution
// while halted is made once, before a run starts, so a run has to end here or
// the instructions after a HLT run instead of the wait.
TEST_F(InstructionsPerTickTest, ARunStopsAtHLT) {
  Load(kProgramAddress, {kOpIncAx, kOpHlt, kOpIncAx, kOpIncAx});
  WarmCache(2);

  EXPECT_EQ(RunOneTick(), 2u);
  EXPECT_TRUE(cpu_.is_halted);
  // The INC AX instructions after the HLT did not run.
  EXPECT_EQ(cpu_.registers[Y_CPU_AX], 1u);
}

// An instruction can raise an interrupt on itself, and that interrupt is
// dispatched at the end of the tick. Carrying on would run the instructions
// after it before the handler.
TEST_F(InstructionsPerTickTest, ARunStopsAtASoftwareInterrupt) {
  Load(kProgramAddress, {kOpIncAx, kOpInt3, kOpIncAx, kOpIncAx});
  // INT 3 vectors through IVT entry 3.
  Load(3 * 4, {kHandlerAddress & 0xFF, kHandlerAddress >> 8, 0x00, 0x00});
  Load(kHandlerAddress, {kOpIret});
  WarmCache(2);

  EXPECT_EQ(RunOneTick(), 2u);
  // The tick ended in the handler rather than after the INT.
  EXPECT_EQ(cpu_.registers[Y_CPU_IP], kHandlerAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX], 1u);
}

// A divide error is the same case reached without an explicit INT.
TEST_F(InstructionsPerTickTest, ARunStopsAtADivideError) {
  Load(kProgramAddress, {kOpGroup3Byte, kModRmDivBl, kOpIncAx, kOpIncAx});
  Load(0 * 4, {kHandlerAddress & 0xFF, kHandlerAddress >> 8, 0x00, 0x00});
  Load(kHandlerAddress, {kOpIret});
  WarmCache(1);
  // BL is zero, so DIV BL raises interrupt 0.
  cpu_.registers[Y_CPU_BX] = 0;

  EXPECT_EQ(RunOneTick(), 1u);
  EXPECT_EQ(cpu_.registers[Y_CPU_IP], kHandlerAddress);
}

// A port access is the one instruction whose handler looks at the clock, and
// the host is only told what a tick cost once the tick is over. So a port
// access gets a tick to itself: a run ends before one, which is what leaves it
// reading the clock it would have read unbatched, and ends after one, because
// its own side effects can move the deadline the budget was computed from.
TEST_F(InstructionsPerTickTest, APortReadGetsATickToItself) {
  Load(kProgramAddress, {kOpIncAx, kOpInAlImm8, 0x40, kOpIncAx, kOpHlt});
  WarmCache(4);

  // The run ends before the IN rather than taking it as its second
  // instruction.
  EXPECT_EQ(RunOneTick(), 1u);
  EXPECT_EQ(cpu_.registers[Y_CPU_IP], kProgramAddress + 1);
  // The IN runs on its own, and the run does not carry on past it either.
  EXPECT_EQ(RunOneTick(), 1u);
  EXPECT_EQ(cpu_.registers[Y_CPU_IP], kProgramAddress + 3);
  // Ordinary instructions batch again afterwards.
  EXPECT_EQ(RunOneTick(), 2u);
}

TEST_F(InstructionsPerTickTest, APortWriteGetsATickToItself) {
  Load(kProgramAddress, {kOpIncAx, kOpOutImm8Al, 0x40, kOpIncAx, kOpHlt});
  WarmCache(4);

  EXPECT_EQ(RunOneTick(), 1u);
  EXPECT_EQ(cpu_.registers[Y_CPU_IP], kProgramAddress + 1);
  EXPECT_EQ(RunOneTick(), 1u);
  EXPECT_EQ(cpu_.registers[Y_CPU_IP], kProgramAddress + 3);
  EXPECT_EQ(RunOneTick(), 2u);
}

// A taken branch landing directly on a port instruction must still end the run
// before the port access, so the port handler sees an up-to-date clock.
TEST_F(InstructionsPerTickTest, ATakenBranchToAPortInstructionStopsTheRun) {
  // JMP +2 (to kProgramAddress + 4); NOP; NOP; IN AL, 0x40; HLT
  Load(
      kProgramAddress,
      {kOpJmpRel8, 0x02, kOpIncAx, kOpIncAx, kOpInAlImm8, 0x40, kOpHlt});
  // First tick runs JMP and must stop before executing IN AL, 0x40.
  EXPECT_EQ(RunOneTick(), 1u);
  EXPECT_EQ(cpu_.registers[Y_CPU_IP], kProgramAddress + 4);
  // Next tick runs IN AL, 0x40 on its own.
  EXPECT_EQ(RunOneTick(), 1u);
  EXPECT_EQ(cpu_.registers[Y_CPU_IP], kProgramAddress + 6);
}

// TF raises a single-step interrupt after every instruction, taken at the end
// of the tick, so a tick that owes a trap runs exactly one instruction.
TEST_F(InstructionsPerTickTest, TheTrapFlagRunsOneInstructionPerTick) {
  Load(kProgramAddress, {kOpIncAx, kOpIncAx, kOpIncAx, kOpHlt});
  Load(1 * 4, {kHandlerAddress & 0xFF, kHandlerAddress >> 8, 0x00, 0x00});
  Load(kHandlerAddress, {kOpIret});
  WarmCache(3);

  YCPUSetFlag(&cpu_, Y_CPU_TF, true);
  EXPECT_EQ(RunOneTick(), 1u);
  EXPECT_EQ(cpu_.registers[Y_CPU_IP], kHandlerAddress);
}

// The other half of the same rule: an instruction that turns TF on must be the
// last of its run, or the instruction after it runs without trapping.
TEST_F(InstructionsPerTickTest, AnInstructionThatSetsTheTrapFlagEndsTheRun) {
  const uint16_t flags_with_tf = Y_CPU_INITIAL_FLAGS | Y_CPU_TF;
  Load(
      kProgramAddress,
      {kOpMovAxImm16, (uint8_t)(flags_with_tf & 0xFF),
       (uint8_t)(flags_with_tf >> 8), kOpPushAx, kOpPopf, kOpIncAx, kOpHlt});
  Load(1 * 4, {kHandlerAddress & 0xFF, kHandlerAddress >> 8, 0x00, 0x00});
  Load(kHandlerAddress, {kOpIret});
  WarmCache(4);

  // MOV, PUSH and POPF run, and the run ends there. POPF does not trap on
  // itself, so nothing is dispatched yet - what matters is that the INC AX
  // after it did not run inside this tick, because the tick it does run in is
  // the one that owes the trap.
  EXPECT_EQ(RunOneTick(), 3u);
  EXPECT_TRUE(YCPUGetFlag(&cpu_, Y_CPU_TF));
  EXPECT_EQ(cpu_.registers[Y_CPU_IP], kProgramAddress + 5);

  // That next tick runs the one instruction and takes the trap.
  EXPECT_EQ(RunOneTick(), 1u);
  EXPECT_EQ(cpu_.registers[Y_CPU_IP], kHandlerAddress);
}

// An external request is only recognized at the end of a tick, so a run ends
// as soon as one could be waiting.
TEST_F(InstructionsPerTickTest, ARunStopsWhenAnInterruptIsRequested) {
  Load(kProgramAddress, {kOpIncAx, kOpIncAx, kOpIncAx, kOpHlt});
  Load(8 * 4, {kHandlerAddress & 0xFF, kHandlerAddress >> 8, 0x00, 0x00});
  Load(kHandlerAddress, {kOpIret});
  WarmCache(3);

  YCPUSetFlag(&cpu_, Y_CPU_IF, true);
  interrupt_requested_ = true;

  EXPECT_EQ(RunOneTick(), 1u);
  EXPECT_EQ(interrupts_acknowledged_, 1);
  EXPECT_EQ(cpu_.registers[Y_CPU_IP], kHandlerAddress);
}

// A host that supplies no hint cannot be asked whether a request is waiting
// without an acknowledge call, so it gets one instruction per tick rather than
// a guess.
TEST_F(InstructionsPerTickTest, NoInterruptHintRunsOneInstructionPerTick) {
  Load(kProgramAddress, {kOpIncAx, kOpIncAx, kOpIncAx, kOpHlt});
  WarmCache(3);
  cpu_.config.interrupt_request_hint = nullptr;

  EXPECT_EQ(RunOneTick(), 1u);
}

// A run is not limited to straight-line code: at the end of a block, the
// target is looked up in the index (and decoded on a miss) so the run follows
// taken branches.
TEST_F(InstructionsPerTickTest, ARunFollowsATakenBranch) {
  // INC AX / JMP +1 / INC AX (skipped) / INC AX / HLT
  Load(
      kProgramAddress,
      {kOpIncAx, kOpJmpRel8, 0x01, kOpIncAx, kOpIncAx, kOpHlt});
  WarmCache(3);

  EXPECT_EQ(RunOneTick(), 4u);
  // The INC AX that the jump went over did not run.
  EXPECT_EQ(cpu_.registers[Y_CPU_AX], 2u);
  EXPECT_TRUE(cpu_.is_halted);
}

// A branch into uncached code decodes the target block mid-run and carries on
// rather than cutting the tick short.
TEST_F(InstructionsPerTickTest, ARunDecodesTargetBlockOnAMiss) {
  // INC AX / JMP +1 / INC AX (skipped) / INC AX / HLT - completely cold cache.
  Load(
      kProgramAddress,
      {kOpIncAx, kOpJmpRel8, 0x01, kOpIncAx, kOpIncAx, kOpHlt});

  EXPECT_EQ(RunOneTick(), 4u);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX], 2u);
  EXPECT_TRUE(cpu_.is_halted);
}

// A write to the running block's page mid-block must be seen by the very next
// instruction in the same tick, rather than falling through to the stale slot.
TEST_F(
    InstructionsPerTickTest,
    AWriteToTheRunningBlocksPageIsSeenByTheVeryNextInstruction) {
  // MOV BYTE [kProgramAddress + 5], 0x22 (5 bytes); MOV AL, 0x11; HLT.
  // All three decode into one block; executing the first modifies the second's
  // immediate in place before the second runs in the same tick.
  const uint16_t immediate_addr = kProgramAddress + 6;
  Load(
      kProgramAddress,
      {0xC6, 0x06, static_cast<uint8_t>(immediate_addr & 0xFF),
       static_cast<uint8_t>(immediate_addr >> 8), 0x22, 0xB0, 0x11, kOpHlt});

  EXPECT_EQ(RunOneTick(), 3u);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x22u);
  EXPECT_TRUE(cpu_.is_halted);
}

// Even when the write to the running block's page is the 255th write that wraps
// its page generation back to 0 and invalidates the page, the very next
// instruction in the same tick must still re-decode and see the new bytes.
TEST_F(
    InstructionsPerTickTest,
    AGenerationWrapMidBlockIsSeenByTheVeryNextInstruction) {
  const uint16_t immediate_addr = kProgramAddress + 6;
  Load(
      kProgramAddress,
      {0xC6, 0x06, static_cast<uint8_t>(immediate_addr & 0xFF),
       static_cast<uint8_t>(immediate_addr >> 8), 0x22, 0xB0, 0x11, kOpHlt});
  // Warm the block at generation 1, then advance the page to 0xFF so the store
  // inside the block is the write that wraps it to 0.
  WarmCache(1);
  // Restore original immediate before poking generation to 0xFF, keeping the
  // cached block valid at generation 0xFF.
  memory_[immediate_addr] = 0x11;
  cpu_.code_page_generation[kProgramAddress >> Y_CPU_CODE_PAGE_SHIFT] = 0xFF;
  for (uint32_t i = 0; i < kNumCacheEntries; ++i) {
    if (YCPUGetDecodeCacheEntryGeneration(&cache_[i]) != 0) {
      cache_[i].tag =
          (cache_[i].tag & ~((uint32_t)Y_CPU_DECODE_CACHE_TAG_GENERATION_MASK
                             << Y_CPU_DECODE_CACHE_TAG_GENERATION_SHIFT)) |
          ((uint32_t)0xFF << Y_CPU_DECODE_CACHE_TAG_GENERATION_SHIFT);
    }
  }

  EXPECT_EQ(RunOneTick(), 3u);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x22u);
  EXPECT_TRUE(cpu_.is_halted);
}

// An interrupt enabled mid-block (STI with an external request already
// pending) must end the run immediately so the interrupt is serviced before
// the rest of the block runs.
TEST_F(InstructionsPerTickTest, AnInterruptArrivingMidBlockStopsTheRun) {
  // INC AX; STI; INC AX; HLT - all in one straight-line block.
  Load(kProgramAddress, {kOpIncAx, 0xFB, kOpIncAx, kOpHlt});
  Load(8 * 4, {kHandlerAddress & 0xFF, kHandlerAddress >> 8, 0x00, 0x00});
  Load(kHandlerAddress, {kOpIret});
  WarmCache(2);

  // Interrupt is already requested while IF is clear; the hint is true so the
  // run stops after the first instruction and acknowledges once IF becomes set.
  YCPUSetFlag(&cpu_, Y_CPU_IF, false);
  interrupt_requested_ = true;

  // First tick: runs INC AX, stops because hint is true (IF is clear so not
  // yet taken).
  EXPECT_EQ(RunOneTick(), 1u);
  EXPECT_EQ(interrupts_acknowledged_, 0);
  // Second tick: runs STI mid-block, stops because hint is true, and takes IRQ.
  EXPECT_EQ(RunOneTick(), 1u);
  EXPECT_EQ(interrupts_acknowledged_, 1);
  EXPECT_EQ(cpu_.registers[Y_CPU_IP], kHandlerAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX], 1u);
}

// Writing over cached code invalidates it so the next tick executes the new
// bytes rather than the stale decode.
TEST_F(InstructionsPerTickTest, ARunReDecodesCodeThatHasBeenWrittenOver) {
  Load(kProgramAddress, {0xB0, 0x11, 0xB3, 0x22, kOpHlt});
  WarmCache(2);
  // Rewriting the second instruction discards the page's decodes.
  Load(kProgramAddress + 2, {0xB3, 0x99});

  EXPECT_EQ(RunOneTick(), 3u);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x11u);
  EXPECT_EQ(cpu_.registers[Y_CPU_BX] & 0xFF, 0x99u);
}

// The clock is charged what the whole run cost, since that is what the caller
// advances the rest of the machine by.
TEST_F(InstructionsPerTickTest, TheTickIsChargedForTheWholeRun) {
  Load(kProgramAddress, {kOpIncAx, kOpIncAx, kOpIncAx, kOpHlt});
  WarmCache(3);

  YCPUTick(&cpu_, 0);
  const uint16_t inc_cycles = cpu_.cycles_this_tick;
  Reset();
  cpu_.registers[Y_CPU_IP] = kProgramAddress + 3;
  YCPUTick(&cpu_, 0);
  const uint16_t hlt_cycles = cpu_.cycles_this_tick;
  Reset();

  EXPECT_EQ(RunOneTick(), 4u);
  EXPECT_EQ(cpu_.cycles_this_tick, 3 * inc_cycles + hlt_cycles);
}

}  // namespace
