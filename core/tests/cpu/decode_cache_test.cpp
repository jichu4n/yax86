#include <string>
#include <vector>

#include "cpu.h"
#include "gtest/gtest.h"

namespace {

// Two 64KB segments, so that a segment wrap has somewhere to wrap to.
constexpr uint32_t kMemorySize = 0x20000;
// A non-power-of-two pool size paired with an independently sized power-of-two
// index: large enough for multi-instruction blocks without accidental eviction,
// while still exercising decoupled pool/index geometry throughout the suite.
constexpr uint32_t kNumCacheEntries = 48;
constexpr uint32_t kNumCacheIndexEntries = 64;

static_assert(
    sizeof(YCPUInstruction) == 12,
    "YCPUInstruction must stay 12 bytes (11 bytes used + 1 spare byte)");
static_assert(
    sizeof(YCPUDecodeCacheEntry) == 16,
    "YCPUDecodeCacheEntry must stay 16 bytes so 768 slots fit in 12KB");

constexpr uint32_t kProgramAddress = 0x0100;

enum : uint8_t {
  // MOV AL, imm8
  kOpMovAlImm8 = 0xB0,
  // MOV CL, imm8
  kOpMovClImm8 = 0xB1,
  // MOV BL, imm8
  kOpMovBlImm8 = 0xB3,
  // INC AX
  kOpIncAx = 0x40,
  // INC BX
  kOpIncBx = 0x43,
  // MOV AL, moffs8
  kOpMovAlMoffs8 = 0xA0,
  // MOV r8, r/m8
  kOpMovR8Rm8 = 0x8A,
  // RET (near)
  kOpRet = 0xC3,
  // JMP rel8
  kOpJmpRel8 = 0xEB,
  // JE rel8
  kOpJeRel8 = 0x74,
  // POP CS (undocumented 8086)
  kOpPopCs = 0x0F,
  // MOV sreg, r/m16
  kOpMovSregRm16 = 0x8E,
  // Group 5 (INC/DEC/CALL/JMP/PUSH r/m16)
  kOpGroup5 = 0xFF,
  // NOP
  kOpNop = 0x90,
  // HLT
  kOpHlt = 0xF4,
  // ModR/M byte selecting AL as the destination and [BX] as the source, which
  // is an address the CPU has to compute rather than a register.
  kModRmAlFromBx = 0x07,
};

// A cached decode is not observable from the outside, so every test here makes
// it observable the same way: change the instruction bytes without telling the
// CPU, and see which instruction runs. The old one means the decode was
// reused; the new one means it was not. Poking memory behind the CPU's back is
// exactly what a host must not do, which is what makes it the lever here.
class DecodeCacheTest : public ::testing::Test {
 protected:
  void SetUp() override {
    Init(cache_, cache_index_, kNumCacheEntries, kNumCacheIndexEntries);
  }

  // The cache is part of the config, so choosing a different one means
  // initializing again.
  void Init(
      YCPUDecodeCacheEntry* entries, uint16_t* index, uint32_t num_entries,
      uint32_t num_index_entries) {
    memory_.assign(kMemorySize, 0);
    cpu_ = YCPUState{};
    cpu_.config.context = this;
    cpu_.config.read_memory_byte = TestReadMemoryByte;
    cpu_.config.write_memory_byte = TestWriteMemoryByte;
    cpu_.config.get_instruction_fetch_window = GetInstructionFetchWindow;
    cpu_.config.interrupt_request_hint = &interrupt_requested_;
    cpu_.config.decode_cache = entries;
    cpu_.config.decode_cache_index = index;
    cpu_.config.decode_cache_num_entries = num_entries;
    cpu_.config.decode_cache_index_num_entries = num_index_entries;
    YCPUInit(&cpu_);
    YCPUSetDirectDataWindow(&cpu_, memory_.data(), kMemorySize);
    cpu_.registers[Y_CPU_CS] = 0;
    cpu_.registers[Y_CPU_DS] = 0;
    cpu_.registers[Y_CPU_SS] = 0;
    cpu_.registers[Y_CPU_SP] = 0xFFFE;
    cpu_.registers[Y_CPU_IP] = kProgramAddress;
  }

  // Computes the set byte offset for address matching the CPU's address hash.
  uint32_t IndexSetOffset(uint32_t address) const {
    const uint32_t hash = address ^ (address >> 8) ^ (address >> 14);
    return (hash << 3) & cpu_.decode_cache_index_set_mask;
  }

  // Writes the way a host is supposed to, so anything decoded from those bytes
  // is discarded.
  void Write(uint32_t address, const std::vector<uint8_t>& bytes) {
    for (size_t i = 0; i < bytes.size(); ++i) {
      YCPUNotifyMemoryWrite(&cpu_, address + i);
      memory_[address + i] = bytes[i];
    }
  }

  // Writes without telling the CPU, which is what makes a reused decode
  // visible.
  void PokeBehindTheCPUsBack(
      uint32_t address, const std::vector<uint8_t>& bytes) {
    for (size_t i = 0; i < bytes.size(); ++i) {
      memory_[address + i] = bytes[i];
    }
  }

  void RunAt(uint16_t ip) {
    cpu_.registers[Y_CPU_IP] = ip;
    ASSERT_EQ(YCPUTick(&cpu_, 0), Y_CPU_TICK_EXECUTED);
  }

  static uint8_t TestReadMemoryByte(YCPUState* cpu, uint32_t address) {
    DecodeCacheTest* self = static_cast<DecodeCacheTest*>(cpu->config.context);
    return address < self->memory_.size() ? self->memory_[address] : 0xFF;
  }

  static void TestWriteMemoryByte(
      YCPUState* cpu, uint32_t address, uint8_t value) {
    DecodeCacheTest* self = static_cast<DecodeCacheTest*>(cpu->config.context);
    if (address < self->memory_.size()) {
      self->memory_[address] = value;
    }
  }

  static void RecordLogLine(
      void* context, YLogKind kind, const YLogModule* module, YLogLevel level,
      const char* line, size_t length) {
    (void)kind;
    (void)module;
    (void)level;
    static_cast<DecodeCacheTest*>(context)->log_lines_.push_back(
        std::string(line, length));
  }

  static void GetInstructionFetchWindow(YCPUState* cpu, uint32_t address) {
    DecodeCacheTest* self = static_cast<DecodeCacheTest*>(cpu->config.context);
    if (address >= self->memory_.size()) {
      cpu->instruction_fetch_window.data = nullptr;
      return;
    }
    cpu->instruction_fetch_window.data = self->memory_.data();
    cpu->instruction_fetch_window.start = 0;
    cpu->instruction_fetch_window.end =
        static_cast<uint32_t>(self->memory_.size());
  }

  std::vector<std::string> log_lines_;
  std::vector<uint8_t> memory_;
  YCPUState cpu_ = {};
  YCPUDecodeCacheEntry cache_[kNumCacheEntries] = {};
  uint16_t cache_index_[kNumCacheIndexEntries] = {};
  bool interrupt_requested_ = false;
};

TEST_F(DecodeCacheTest, ARepeatedInstructionIsAnsweredFromTheCache) {
  Write(kProgramAddress, {kOpMovAlImm8, 0x11});
  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x11);

  PokeBehindTheCPUsBack(kProgramAddress, {kOpMovAlImm8, 0x22});
  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x11);
}

TEST_F(DecodeCacheTest, AReportedWriteDiscardsTheDecode) {
  Write(kProgramAddress, {kOpMovAlImm8, 0x11});
  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x11);

  Write(kProgramAddress, {kOpMovAlImm8, 0x22});
  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x22);
}

// The case the page generations exist for: the write is one the CPU makes
// itself, so nothing outside the core has to notice it happened.
TEST_F(DecodeCacheTest, SelfModifyingCodeIsSeen) {
  // MOV BYTE [0x101], 0x22, which overwrites the immediate of the instruction
  // below. Both are written before anything runs, so the CPU's own store is
  // the only thing happening between the two executions of that instruction -
  // Write() reports what it writes and would otherwise be what discarded the
  // decode. The patcher also lands in a different entry than its target, so an
  // eviction cannot stand in for the write.
  const uint32_t patcher = kProgramAddress + 0x21;
  Write(patcher, {0xC6, 0x06, 0x01, 0x01, 0x22});
  Write(kProgramAddress, {kOpMovAlImm8, 0x11});

  RunAt(kProgramAddress);
  ASSERT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x11);

  RunAt(patcher);
  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x22);
}

TEST_F(DecodeCacheTest, AWriteToAnotherPageKeepsTheDecode) {
  Write(kProgramAddress, {kOpMovAlImm8, 0x11});
  RunAt(kProgramAddress);

  YCPUNotifyMemoryWrite(&cpu_, kProgramAddress + Y_CPU_CODE_PAGE_SIZE);
  PokeBehindTheCPUsBack(kProgramAddress, {kOpMovAlImm8, 0x22});
  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x11);
}

// A page generation is a byte, so enough writes bring it back to what a decode
// taken before them recorded. Nothing about the entry says it is stale at that
// point, which is why the wrap discards the page's decodes.
TEST_F(DecodeCacheTest, AGenerationComingBackRoundDiscardsThePagesDecodes) {
  const uint32_t other = kProgramAddress + 0x21;
  // End each snippet with RET so decoding ahead does not fill the pool.
  Write(kProgramAddress, {kOpMovAlImm8, 0x11, kOpRet});
  Write(other, {kOpMovBlImm8, 0x33, kOpRet});
  RunAt(kProgramAddress);

  // Exactly as many as bring the count back to where a page starts, then a
  // decode of something else on the page to start it counting again: the
  // generation now reads what the first decode recorded.
  for (int i = 0; i < 255; ++i) {
    YCPUNotifyMemoryWrite(&cpu_, kProgramAddress);
  }
  RunAt(other);
  PokeBehindTheCPUsBack(kProgramAddress, {kOpMovAlImm8, 0x22, kOpRet});
  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x22);
}

// Only that page's: a program writes its stack and data far more often than
// its code, and what is cached from the pages around them is still good.
TEST_F(DecodeCacheTest, AGenerationComingBackRoundKeepsOtherPagesDecodes) {
  const uint32_t other_page = kProgramAddress + Y_CPU_CODE_PAGE_SIZE + 0x21;
  Write(kProgramAddress, {kOpMovAlImm8, 0x11});
  Write(other_page, {kOpMovBlImm8, 0x33});
  RunAt(kProgramAddress);
  RunAt(other_page);

  for (int i = 0; i < 255; ++i) {
    YCPUNotifyMemoryWrite(&cpu_, other_page);
  }
  PokeBehindTheCPUsBack(kProgramAddress, {kOpMovAlImm8, 0x22});
  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x11);
}

// A page nothing is cached from has nothing to discard, so writes to it are
// not counted, however many - and the first decode kept from it afterwards is
// discarded by the first write after that.
TEST_F(DecodeCacheTest, WritesToAPageHoldingNoDecodesAreNotCounted) {
  for (int i = 0; i < 1000; ++i) {
    YCPUNotifyMemoryWrite(&cpu_, kProgramAddress);
  }
  EXPECT_EQ(cpu_.code_page_generation[0], 0);

  Write(kProgramAddress, {kOpMovAlImm8, 0x11});
  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.code_page_generation[0], 1);

  Write(kProgramAddress, {kOpMovAlImm8, 0x22});
  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x22);
}

// The page count goes back to uncounted when its decodes are discarded, so a
// page that once held code and now holds a stack stops costing a walk of the
// cache every 255 writes.
TEST_F(DecodeCacheTest, DiscardingAPagesDecodesStopsItsWritesBeingCounted) {
  Write(kProgramAddress, {kOpMovAlImm8, 0x11});
  RunAt(kProgramAddress);
  for (int i = 0; i < 255; ++i) {
    YCPUNotifyMemoryWrite(&cpu_, kProgramAddress);
  }
  EXPECT_EQ(cpu_.code_page_generation[0], 0);
  YCPUNotifyMemoryWrite(&cpu_, kProgramAddress);
  EXPECT_EQ(cpu_.code_page_generation[0], 0);
}

// An instruction is keyed on the page its first byte is on, which says nothing
// about later bytes on the next page - so it is not kept.
TEST_F(DecodeCacheTest, AnInstructionStraddlingAPageBoundaryIsNotCached) {
  const uint32_t straddling = Y_CPU_CODE_PAGE_SIZE - 1;
  Write(straddling, {kOpMovAlImm8, 0x11});
  RunAt(straddling);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x11);

  PokeBehindTheCPUsBack(straddling, {kOpMovAlImm8, 0x22});
  RunAt(straddling);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x22);
}

// The other boundary an instruction can cross. IP wraps within the segment
// where the linear address does not, so the second byte here comes from 64KB
// below the first.
TEST_F(DecodeCacheTest, AnInstructionWrappingTheSegmentIsNotCached) {
  cpu_.registers[Y_CPU_CS] = 0x1000;
  const uint16_t last_offset = 0xFFFF;
  const uint32_t opcode_address = 0x1FFFF;
  const uint32_t immediate_address = 0x10000;
  Write(opcode_address, {kOpMovAlImm8});
  Write(immediate_address, {0x11});
  RunAt(last_offset);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x11);

  PokeBehindTheCPUsBack(immediate_address, {0x22});
  RunAt(last_offset);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x22);
}

// Two addresses a whole cache apart land in the same entry.
TEST_F(DecodeCacheTest, CollidingAddressesDoNotAliasOntoEachOther) {
  const uint32_t first = kProgramAddress;
  const uint32_t second = kProgramAddress + kNumCacheEntries;
  Write(first, {kOpMovAlImm8, 0x11});
  Write(second, {kOpMovBlImm8, 0x22});

  RunAt(first);
  RunAt(second);
  RunAt(first);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x11);
  EXPECT_EQ(cpu_.registers[Y_CPU_BX] & 0xFF, 0x22);
}

// A hit skips the decode, not the accounting - otherwise the emulated clock
// would depend on what happened to be cached.
TEST_F(DecodeCacheTest, AHitAdvancesIPAndChargesCyclesAsTheDecodeDid) {
  Write(kProgramAddress, {kOpMovAlImm8, 0x11});

  RunAt(kProgramAddress);
  const uint16_t ip_after_miss = cpu_.registers[Y_CPU_IP];
  const uint16_t cycles_after_miss = cpu_.cycles_this_tick;

  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_IP], ip_after_miss);
  EXPECT_EQ(cpu_.cycles_this_tick, cycles_after_miss);
}

// An entry records the address computation too, so an entry another
// instruction has since taken over must charge for its own. The two forms
// below differ only in the segment override, which costs two cycles.
TEST_F(DecodeCacheTest, AHitChargesForTheAddressItComputes) {
  constexpr uint16_t kSegmentOverrideCycles = 2;
  const uint32_t plain = kProgramAddress;
  // A whole cache further on, so the two land in the same entry.
  const uint32_t overridden = kProgramAddress + kNumCacheEntries;
  Write(plain, {kOpMovR8Rm8, kModRmAlFromBx});
  Write(overridden, {Y_CPU_PREFIX_ES, kOpMovR8Rm8, kModRmAlFromBx});

  RunAt(plain);
  const uint16_t plain_cycles = cpu_.cycles_this_tick;
  RunAt(plain);
  EXPECT_EQ(cpu_.cycles_this_tick, plain_cycles);

  RunAt(overridden);
  const uint16_t overridden_cycles = cpu_.cycles_this_tick;
  EXPECT_EQ(overridden_cycles, plain_cycles + kSegmentOverrideCycles);
  RunAt(overridden);
  EXPECT_EQ(cpu_.cycles_this_tick, overridden_cycles);

  // Each of these decodes into the entry the other one was holding.
  RunAt(plain);
  EXPECT_EQ(cpu_.cycles_this_tick, plain_cycles);
  RunAt(overridden);
  EXPECT_EQ(cpu_.cycles_this_tick, overridden_cycles);
}

// A failed decode has already written part of an instruction into its slot,
// so the slot must disown its contents first - otherwise it goes on offering
// the address it used to hold alongside the wreckage of a different one. A
// 2-slot pool lets us force the failing decode into the exact slot holding
// `good`.
TEST_F(DecodeCacheTest, AFailedDecodeLeavesNothingBehindInItsEntry) {
  Init(cache_, cache_index_, 2, Y_CPU_DECODE_CACHE_INDEX_MIN_ENTRIES);
  // The cached instruction reads through DS, so an ES override left behind in
  // its entry is visible in AL. The prefix fields are exactly what a failed
  // decode writes and an undisowned entry would keep.
  cpu_.registers[Y_CPU_ES] = 0x0100;
  const uint32_t through_ds = 0x0200;
  const uint32_t through_es = 0x1200;
  Write(through_ds, {0x11});
  Write(through_es, {0x99});

  // MOV AL, [0x0200]; RET fills slots 0 and 1, wrapping decode_cache_head back
  // to slot 0 where `good` sits.
  const uint32_t good = kProgramAddress;
  Write(good, {kOpMovAlMoffs8, through_ds & 0xFF, through_ds >> 8, kOpRet});

  // One prefix longer than a decode will follow, on another page so writing it
  // does not bump `good`'s generation.
  const uint32_t too_many_prefixes = kProgramAddress + Y_CPU_CODE_PAGE_SIZE;
  std::vector<uint8_t> prefixes(Y_CPU_MAX_PREFIX_BYTES + 1, Y_CPU_PREFIX_ES);
  prefixes.push_back(kOpIncBx);
  Write(too_many_prefixes, prefixes);

  RunAt(good);
  ASSERT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x11);
  ASSERT_EQ(cpu_.decode_cache_head, 0u);

  cpu_.registers[Y_CPU_IP] = too_many_prefixes;
  ASSERT_EQ(YCPUTick(&cpu_, 0), Y_CPU_TICK_INVALID);

  RunAt(good);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x11);
}

TEST_F(DecodeCacheTest, InvalidatingDiscardsEveryDecode) {
  Write(kProgramAddress, {kOpMovAlImm8, 0x11, kOpRet});
  RunAt(kProgramAddress);

  YCPUInvalidateDecodeCache(&cpu_);
  EXPECT_EQ(cpu_.decode_cache_head, 0u);
  for (uint32_t i = 0; i < kNumCacheIndexEntries; ++i) {
    EXPECT_EQ(cache_index_[i], Y_CPU_DECODE_CACHE_EMPTY_INDEX);
  }
  PokeBehindTheCPUsBack(kProgramAddress, {kOpMovAlImm8, 0x22, kOpRet});
  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x22);
}

TEST_F(DecodeCacheTest, WithoutACacheEveryInstructionIsDecoded) {
  Init(nullptr, nullptr, 0, 0);
  Write(kProgramAddress, {kOpMovAlImm8, 0x11, kOpRet});
  RunAt(kProgramAddress);

  PokeBehindTheCPUsBack(kProgramAddress, {kOpMovAlImm8, 0x22, kOpRet});
  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x22);
}

// Pool and index sizes are decoupled: a non-power-of-two pool size is accepted
// alongside any valid power-of-two index size.
TEST_F(DecodeCacheTest, PoolAndIndexAreSizedSeparately) {
  Init(cache_, cache_index_, 6, 16);
  ASSERT_EQ(cpu_.config.decode_cache, cache_);
  EXPECT_EQ(cpu_.decode_cache_num_entries, 6u);

  // Fill 5 slots (MOV AL, 0x11; MOV BL, 0x22; MOV CL, 0x33; INC AX; RET),
  // then 1 more slot (RET) to wrap the ring head from 6 back to 0.
  Write(
      kProgramAddress, {kOpMovAlImm8, 0x11, kOpMovBlImm8, 0x22, kOpMovClImm8,
                        0x33, kOpIncAx, kOpRet});
  RunAt(kProgramAddress);
  ASSERT_EQ(cpu_.decode_cache_head, 5u);

  Write(kProgramAddress + 0x20, {kOpRet});
  RunAt(kProgramAddress + 0x20);
  EXPECT_EQ(cpu_.decode_cache_head, 0u);

  // Invalidating must clear all 16 index entries, not 2 * 6 = 12.
  YCPUInvalidateDecodeCache(&cpu_);
  for (uint32_t i = 0; i < 16; ++i) {
    EXPECT_EQ(cache_index_[i], Y_CPU_DECODE_CACHE_EMPTY_INDEX);
  }
}

// An index count that is not a power of two cannot be masked. Running without a
// cache is the safe answer.
TEST_F(DecodeCacheTest, AnIndexCountThatIsNotAPowerOfTwoIsRefused) {
  Init(cache_, cache_index_, kNumCacheEntries, kNumCacheIndexEntries - 1);
  EXPECT_EQ(cpu_.config.decode_cache, nullptr);

  Write(kProgramAddress, {kOpMovAlImm8, 0x11, kOpRet});
  RunAt(kProgramAddress);
  PokeBehindTheCPUsBack(kProgramAddress, {kOpMovAlImm8, 0x22, kOpRet});
  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x22);
}

TEST_F(DecodeCacheTest, ACountBelowMinimumIsRefused) {
  Init(cache_, cache_index_, 1, kNumCacheIndexEntries);
  EXPECT_EQ(cpu_.config.decode_cache, nullptr);
}

TEST_F(DecodeCacheTest, AnIndexCountBelowMinimumIsRefused) {
  Init(cache_, cache_index_, kNumCacheEntries, 2);
  EXPECT_EQ(cpu_.config.decode_cache, nullptr);
}

TEST_F(DecodeCacheTest, AMissingIndexIsRefused) {
  Init(cache_, nullptr, kNumCacheEntries, kNumCacheIndexEntries);
  EXPECT_EQ(cpu_.config.decode_cache, nullptr);
}

TEST_F(DecodeCacheTest, ACountAboveMaximumIsRefused) {
  Init(
      cache_, cache_index_, Y_CPU_DECODE_CACHE_MAX_ENTRIES + 1,
      kNumCacheIndexEntries);
  EXPECT_EQ(cpu_.config.decode_cache, nullptr);
}

TEST_F(DecodeCacheTest, AnIndexCountAboveMaximumIsRefused) {
  Init(
      cache_, cache_index_, kNumCacheEntries,
      Y_CPU_DECODE_CACHE_INDEX_MAX_ENTRIES * 2);
  EXPECT_EQ(cpu_.config.decode_cache, nullptr);
}

TEST_F(DecodeCacheTest, AMinimumCountOfTwoIsAccepted) {
  Init(
      cache_, cache_index_, Y_CPU_DECODE_CACHE_MIN_ENTRIES,
      Y_CPU_DECODE_CACHE_INDEX_MIN_ENTRIES);
  ASSERT_EQ(cpu_.config.decode_cache, cache_);

  Write(kProgramAddress, {kOpMovAlImm8, 0x11, kOpRet});
  RunAt(kProgramAddress);
  PokeBehindTheCPUsBack(kProgramAddress, {kOpMovAlImm8, 0x22, kOpRet});
  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x11);
}

// A host about to run slower than it asked to should be told why.
TEST_F(DecodeCacheTest, ABadCountIsLogged) {
  YLoggerConfig logger_config = {};
  logger_config.context = this;
  logger_config.write_line = RecordLogLine;
  logger_config.enabled_modules = 0xFFFFFFFF;
  logger_config.min_level = Y_LOG_LEVEL_ERROR;
  YLogger logger;
  YLoggerInit(&logger, &logger_config);

  // The logger has to be in place before the init that rejects the count:
  // YCPUInit() clears its own copy of the pointer on the way out, so a second
  // call sees no cache and has nothing to complain about.
  log_lines_.clear();
  cpu_ = YCPUState{};
  cpu_.config.logger = &logger;
  cpu_.config.decode_cache = cache_;
  cpu_.config.decode_cache_index = cache_index_;
  cpu_.config.decode_cache_num_entries = kNumCacheEntries;
  cpu_.config.decode_cache_index_num_entries = kNumCacheIndexEntries - 1;
  YCPUInit(&cpu_);

  EXPECT_EQ(log_lines_.size(), 1u);
  EXPECT_EQ(cpu_.config.decode_cache, nullptr);
}

// A loop is what the cache is for.
TEST_F(DecodeCacheTest, ALoopRunsTheSameWayEveryTimeRound) {
  // INC BX; JMP -3
  Write(kProgramAddress, {kOpIncBx, kOpJmpRel8, 0xFD});
  cpu_.registers[Y_CPU_IP] = kProgramAddress;
  for (int i = 0; i < 16; ++i) {
    ASSERT_EQ(YCPUTick(&cpu_, 0), Y_CPU_TICK_EXECUTED);
    ASSERT_EQ(YCPUTick(&cpu_, 0), Y_CPU_TICK_EXECUTED);
    ASSERT_EQ(cpu_.registers[Y_CPU_IP], kProgramAddress);
    ASSERT_EQ(cpu_.registers[Y_CPU_BX], i + 1);
  }
}

// A block stops after a control transfer instruction, so bytes after it are not
// decoded into the same block.
TEST_F(DecodeCacheTest, ABlockEndsAfterAControlTransfer) {
  // JE +0 (not taken when ZF=0), followed by MOV AL, 0x11; RET.
  Write(kProgramAddress, {kOpJeRel8, 0x00, kOpMovAlImm8, 0x11, kOpRet});
  YCPUSetFlag(&cpu_, Y_CPU_ZF, false);
  RunAt(kProgramAddress);
  // Only the JE was decoded into slot 0; slot 0 must be marked block end.
  EXPECT_EQ(cpu_.decode_cache_head, 1u);
  EXPECT_TRUE(YCPUIsDecodeCacheEntryBlockEnd(&cache_[0]));

  // Because MOV AL, 0x11 was not decoded ahead past JE, poking it must be seen.
  PokeBehindTheCPUsBack(kProgramAddress + 2, {kOpMovAlImm8, 0x22, kOpRet});
  RunAt(kProgramAddress + 2);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x22);
}

// POP CS and MOV CS, r/m16 modify CS, so both must end a block.
TEST_F(DecodeCacheTest, InstructionsModifyingCSEndABlock) {
  // Push segment 0 so POP CS leaves CS=0.
  const uint16_t sp = 0xFFFC;
  cpu_.registers[Y_CPU_SP] = sp;
  Write(sp, {0x00, 0x00});
  Write(kProgramAddress, {kOpPopCs, kOpMovAlImm8, 0x11, kOpRet});
  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.decode_cache_head, 1u);
  EXPECT_TRUE(YCPUIsDecodeCacheEntryBlockEnd(&cache_[0]));

  // MOV CS, AX (8E C8: mod=3, reg=1 (CS), rm=0 (AX)), followed by MOV AL, 0x33.
  cpu_.registers[Y_CPU_AX] = 0;
  const uint32_t mov_cs_addr = kProgramAddress + 0x20;
  Write(mov_cs_addr, {kOpMovSregRm16, 0xC8, kOpMovAlImm8, 0x33, kOpRet});
  const uint16_t head_before = cpu_.decode_cache_head;
  RunAt(mov_cs_addr);
  EXPECT_EQ(cpu_.decode_cache_head, head_before + 1);
  EXPECT_TRUE(YCPUIsDecodeCacheEntryBlockEnd(&cache_[head_before]));

  // Group 5 indirect JMP AX (FF E0: mod=3, reg=4, rm=0).
  const uint32_t jmp_ax_addr = kProgramAddress + 0x40;
  cpu_.registers[Y_CPU_AX] = jmp_ax_addr + 2;
  Write(jmp_ax_addr, {kOpGroup5, 0xE0, kOpMovAlImm8, 0x44, kOpRet});
  const uint16_t head_before_jmp = cpu_.decode_cache_head;
  RunAt(jmp_ax_addr);
  EXPECT_EQ(cpu_.decode_cache_head, head_before_jmp + 1);
  EXPECT_TRUE(YCPUIsDecodeCacheEntryBlockEnd(&cache_[head_before_jmp]));
}

// A block stops before an instruction that would cross a code page boundary,
// while an instruction ending right at the page boundary is kept and ends it.
TEST_F(DecodeCacheTest, ABlockEndsAtACodePageBoundary) {
  // Two 1-byte NOPs ending at byte 511, then a 2-byte MOV AL, 0x11 straddling
  // 511..512.
  const uint32_t start = Y_CPU_CODE_PAGE_SIZE - 3;
  Write(start, {kOpNop, kOpNop, kOpMovAlImm8, 0x11, kOpRet});
  RunAt(start);
  // Only the two NOPs fit inside page 0; the straddling MOV AL must not be in
  // the block.
  EXPECT_EQ(cpu_.decode_cache_head, 2u);
  EXPECT_FALSE(YCPUIsDecodeCacheEntryBlockEnd(&cache_[0]));
  EXPECT_TRUE(YCPUIsDecodeCacheEntryBlockEnd(&cache_[1]));

  // Now place an instruction ending exactly at byte 512 (offset 510..511).
  YCPUInvalidateDecodeCache(&cpu_);
  Write(
      Y_CPU_CODE_PAGE_SIZE - 3,
      {kOpNop, kOpMovAlImm8, 0x11, kOpMovBlImm8, 0x22, kOpRet});
  RunAt(Y_CPU_CODE_PAGE_SIZE - 3);
  EXPECT_EQ(cpu_.decode_cache_head, 2u);
  EXPECT_FALSE(YCPUIsDecodeCacheEntryBlockEnd(&cache_[0]));
  EXPECT_TRUE(YCPUIsDecodeCacheEntryBlockEnd(&cache_[1]));
  // The MOV BL on the next page was not cached, so poking it is observed.
  PokeBehindTheCPUsBack(Y_CPU_CODE_PAGE_SIZE, {kOpMovBlImm8, 0x99, kOpRet});
  RunAt(Y_CPU_CODE_PAGE_SIZE);
  EXPECT_EQ(cpu_.registers[Y_CPU_BX] & 0xFF, 0x99);
}

// A block stops before an instruction wrapping the 64KB segment, while a
// 1-byte instruction at 0xFFFF is kept and ends the block.
TEST_F(DecodeCacheTest, ABlockEndsAtASegmentBoundary) {
  cpu_.registers[Y_CPU_CS] = 0x1000;
  // 0xFFFE: NOP; 0xFFFF: NOP (ends right at 0x10000); 0x0000: MOV AL, 0x11.
  Write(0x1FFFE, {kOpNop, kOpNop});
  Write(0x10000, {kOpMovAlImm8, 0x11, kOpRet});
  RunAt(0xFFFE);
  EXPECT_EQ(cpu_.decode_cache_head, 2u);
  EXPECT_FALSE(YCPUIsDecodeCacheEntryBlockEnd(&cache_[0]));
  EXPECT_TRUE(YCPUIsDecodeCacheEntryBlockEnd(&cache_[1]));

  // Poking 0x10000 must be seen because the block did not wrap past 0xFFFF.
  PokeBehindTheCPUsBack(0x10000, {kOpMovAlImm8, 0x22, kOpRet});
  RunAt(0x0000);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x22);
}

// A straight-line block is capped at Y_CPU_DECODE_CACHE_MAX_BLOCK_LENGTH
// instructions.
TEST_F(DecodeCacheTest, ABlockEndsAtMaximumLength) {
  constexpr uint32_t kTotal = Y_CPU_DECODE_CACHE_MAX_BLOCK_LENGTH + 4;
  std::vector<uint8_t> code(kTotal + 1, kOpIncAx);
  code[kTotal] = kOpRet;
  Write(kProgramAddress, code);

  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.decode_cache_head, Y_CPU_DECODE_CACHE_MAX_BLOCK_LENGTH);
  EXPECT_TRUE(YCPUIsDecodeCacheEntryBlockEnd(
      &cache_[Y_CPU_DECODE_CACHE_MAX_BLOCK_LENGTH - 1]));
  EXPECT_FALSE(YCPUIsDecodeCacheEntryBlockEnd(&cache_[0]));

  // The instruction right after the max-length block was not decoded yet, so
  // poking it must take effect.
  const uint16_t after_block =
      kProgramAddress + Y_CPU_DECODE_CACHE_MAX_BLOCK_LENGTH;
  PokeBehindTheCPUsBack(after_block, {kOpMovAlImm8, 0x55, kOpRet});
  RunAt(after_block);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x55);
}

// Within a run, straight-line execution falls through to the next slot in the
// pool without re-decoding or consulting the index.
TEST_F(DecodeCacheTest, StraightLineExecutionFallsThroughToNextSlot) {
  // MOV AL, 0x11; MOV BL, 0x22; MOV CL, 0x33; HLT; RET (RET ends the block).
  Write(
      kProgramAddress, {kOpMovAlImm8, 0x11, kOpMovBlImm8, 0x22, kOpMovClImm8,
                        0x33, kOpHlt, kOpRet});
  // Decode the whole block by running just the first instruction.
  RunAt(kProgramAddress);
  ASSERT_EQ(cpu_.decode_cache_head, 5u);

  // Poke memory behind the CPU's back AND clear the index entries for slots
  // 1..3 so that executing them in one tick proves fall-through used the pool
  // directly rather than the index or memory.
  PokeBehindTheCPUsBack(
      kProgramAddress, {kOpMovAlImm8, 0x99, kOpMovBlImm8, 0x88, kOpMovClImm8,
                        0x77, kOpHlt, kOpRet});
  for (uint32_t i = 0; i < kNumCacheIndexEntries; ++i) {
    if (cache_index_[i] != 0 &&
        cache_index_[i] != Y_CPU_DECODE_CACHE_EMPTY_INDEX) {
      cache_index_[i] = Y_CPU_DECODE_CACHE_EMPTY_INDEX;
    }
  }

  cpu_.registers[Y_CPU_AX] = 0;
  cpu_.registers[Y_CPU_BX] = 0;
  cpu_.registers[Y_CPU_CX] = 0;
  cpu_.registers[Y_CPU_IP] = kProgramAddress;
  ASSERT_EQ(YCPUTick(&cpu_, UINT16_MAX), Y_CPU_TICK_EXECUTED);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x11);
  EXPECT_EQ(cpu_.registers[Y_CPU_BX] & 0xFF, 0x22);
  EXPECT_EQ(cpu_.registers[Y_CPU_CX] & 0xFF, 0x33);
  EXPECT_TRUE(cpu_.is_halted);
}

// Every instruction in a block is indexed, so a jump into the middle of a live
// block reuses it from that instruction onwards without re-decoding.
TEST_F(DecodeCacheTest, JumpingIntoTheMiddleOfABlockReusesIt) {
  // MOV AL, 0x11 (2B); MOV BL, 0x22 (2B); MOV CL, 0x33 (2B); HLT (1B); RET (1B)
  Write(
      kProgramAddress, {kOpMovAlImm8, 0x11, kOpMovBlImm8, 0x22, kOpMovClImm8,
                        0x33, kOpHlt, kOpRet});
  RunAt(kProgramAddress);
  const uint16_t head_after_first = cpu_.decode_cache_head;
  ASSERT_EQ(head_after_first, 5u);

  // Overwrite memory behind the CPU's back, then jump straight to MOV BL.
  PokeBehindTheCPUsBack(
      kProgramAddress + 2,
      {kOpMovBlImm8, 0x99, kOpMovClImm8, 0x88, kOpHlt, kOpRet});
  cpu_.registers[Y_CPU_BX] = 0;
  cpu_.registers[Y_CPU_CX] = 0;
  cpu_.registers[Y_CPU_IP] = kProgramAddress + 2;
  ASSERT_EQ(YCPUTick(&cpu_, UINT16_MAX), Y_CPU_TICK_EXECUTED);

  // Must have reused slots 1..3 without allocating any new pool slots.
  EXPECT_EQ(cpu_.decode_cache_head, head_after_first);
  EXPECT_EQ(cpu_.registers[Y_CPU_BX] & 0xFF, 0x22);
  EXPECT_EQ(cpu_.registers[Y_CPU_CX] & 0xFF, 0x33);
  EXPECT_TRUE(cpu_.is_halted);
}

// After a page generation wrap drops a page's slots to generation 0, a stale
// index entry still pointing at one of those slots must not false-hit on the
// next fetch even while code_page_generation[page] is still 0.
TEST_F(
    DecodeCacheTest,
    APageWrapInvalidatedSlotDoesNotMatchWhileGenerationIsZero) {
  Write(kProgramAddress, {kOpMovAlImm8, 0x11, kOpRet});
  RunAt(kProgramAddress);

  // Wrap generation back to 0 without executing anything else on the page.
  for (int i = 0; i < 255; ++i) {
    YCPUNotifyMemoryWrite(&cpu_, kProgramAddress);
  }
  ASSERT_EQ(
      cpu_.code_page_generation[kProgramAddress >> Y_CPU_CODE_PAGE_SHIFT], 0u);

  PokeBehindTheCPUsBack(kProgramAddress, {kOpMovAlImm8, 0x44, kOpRet});
  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x44);
}

// Ring eviction overwrites the oldest slots so stale index entries pointing to
// those slots no longer match their old addresses, while leaving untouched tail
// slots of a partially overwritten block live and usable.
TEST_F(DecodeCacheTest, RingEvictionInvalidatesEvictedSlots) {
  Init(cache_, cache_index_, 4, 8);
  // Block A at 0x100: MOV AL, 0x11; MOV BL, 0x22; RET -> slots 0, 1, 2.
  Write(kProgramAddress, {kOpMovAlImm8, 0x11, kOpMovBlImm8, 0x22, kOpRet});
  RunAt(kProgramAddress);
  ASSERT_EQ(cpu_.decode_cache_head, 3u);

  // Block B at 0x110: RET -> slot 3, wraps head to 0.
  Write(kProgramAddress + 0x10, {kOpRet});
  RunAt(kProgramAddress + 0x10);
  ASSERT_EQ(cpu_.decode_cache_head, 0u);

  // Block C at 0x120: MOV CL, 0x33; RET -> overwrites slots 0 and 1 (evicting
  // MOV AL and MOV BL), leaving slot 2 (RET at 0x104) intact.
  Write(kProgramAddress + 0x20, {kOpMovClImm8, 0x33, kOpRet});
  RunAt(kProgramAddress + 0x20);
  ASSERT_EQ(cpu_.decode_cache_head, 2u);

  // Evicted MOV AL at 0x100 must re-decode the new poked bytes.
  PokeBehindTheCPUsBack(kProgramAddress, {kOpMovAlImm8, 0x77, kOpRet});
  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x77);
}

// When more than 4 live instructions hash to the same 4-way set, the least
// recently used way is evicted from the index while the other 4 stay hit.
TEST_F(DecodeCacheTest, AnIndexSetFillingUpEvictsLeastRecentlyUsed) {
  // Collect 5 addresses that map to the same index set, spaced 4 bytes apart
  // (each holding a 3-byte MOV AL, imm8; RET block).
  std::vector<uint32_t> addrs;
  const uint32_t target_set = IndexSetOffset(kProgramAddress);
  for (uint32_t a = kProgramAddress; addrs.size() < 5; a += 4) {
    if (IndexSetOffset(a) == target_set) {
      addrs.push_back(a);
    }
  }
  ASSERT_EQ(addrs.size(), 5u);

  for (size_t i = 0; i < addrs.size(); ++i) {
    Write(addrs[i], {kOpMovAlImm8, static_cast<uint8_t>(0x10 + i), kOpRet});
  }

  // Fill all 4 ways of the set with addrs[0..3].
  for (size_t i = 0; i < 4; ++i) {
    RunAt(addrs[i]);
  }
  // Touch addrs[0] so it becomes most recently used, leaving addrs[1] as LRU.
  RunAt(addrs[0]);
  // Insert addrs[4]: must evict addrs[1] from the set, not addrs[0].
  RunAt(addrs[4]);

  // Poke both addrs[0] and addrs[1] behind the CPU's back.
  PokeBehindTheCPUsBack(addrs[0], {kOpMovAlImm8, 0xAA, kOpRet});
  PokeBehindTheCPUsBack(addrs[1], {kOpMovAlImm8, 0xBB, kOpRet});

  // addrs[0] is still in the index (returns old 0x10); addrs[1] was evicted
  // from the index and re-decodes (returns new 0xBB).
  RunAt(addrs[0]);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x10);
  RunAt(addrs[1]);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0xBB);
}

// If speculative decode-ahead hits an instruction with too many prefixes, the
// first instruction still succeeds and ends the block cleanly.
TEST_F(DecodeCacheTest, ADecodeAheadFailureEndsTheBlockWithoutFailingTheTick) {
  std::vector<uint8_t> code(2 + Y_CPU_MAX_PREFIX_BYTES + 2, Y_CPU_PREFIX_ES);
  code[0] = kOpMovAlImm8;
  code[1] = 0x42;
  code.back() = kOpNop;
  Write(kProgramAddress, code);

  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x42);
  EXPECT_EQ(cpu_.decode_cache_head, 1u);
  EXPECT_TRUE(YCPUIsDecodeCacheEntryBlockEnd(&cache_[0]));

  // Stepping onto the invalid instruction itself still reports failure.
  cpu_.registers[Y_CPU_IP] = kProgramAddress + 2;
  EXPECT_EQ(YCPUTick(&cpu_, 0), Y_CPU_TICK_INVALID);
}

// Even when CS is not aligned to a code page boundary (so CS:0xFFFF sits in the
// middle of a page), an instruction wrapping IP past 0xFFFF must not be cached.
TEST_F(DecodeCacheTest, AnInstructionWrappingAnUnalignedSegmentIsNotCached) {
  cpu_.registers[Y_CPU_CS] = 0x0001;
  // Linear address 0x0001:0xFFFF = 0x1000F (mid-page); wraps to 0x0001:0x0000 =
  // 0x00010.
  memory_[0x1000F] = kOpMovAlImm8;
  memory_[0x00010] = 0x11;
  RunAt(0xFFFF);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x11);

  memory_[0x00010] = 0x22;
  RunAt(0xFFFF);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x22);
}

// Disowning a pool slot before decoding writes Y_CPU_DECODE_CACHE_INVALID_TAG
// so that if the new decode fails, a stale index entry for the slot's previous
// occupant cannot false-match even if that page's generation later returns to
// 0.
TEST_F(
    DecodeCacheTest,
    AFailedDecodeDoesNotLeaveAnOldAddressMatchableAtGenerationZero) {
  Init(cache_, cache_index_, 2, Y_CPU_DECODE_CACHE_INDEX_MIN_ENTRIES);
  // Fill slot 0 (MOV AL, 0x11) and slot 1 (RET); head wraps back to slot 0.
  Write(kProgramAddress, {kOpMovAlImm8, 0x11, kOpRet});
  RunAt(kProgramAddress);
  ASSERT_EQ(cpu_.decode_cache_head, 0u);
  // Promote slot 0 (kProgramAddress) back to way 0 of the set.
  RunAt(kProgramAddress);

  // Trigger a failing decode at another address that reuses slot 0.
  const uint16_t bad_addr = kProgramAddress + Y_CPU_CODE_PAGE_SIZE;
  std::vector<uint8_t> bad(Y_CPU_MAX_PREFIX_BYTES + 2, Y_CPU_PREFIX_ES);
  bad.back() = kOpIncAx;
  Write(bad_addr, bad);
  cpu_.registers[Y_CPU_IP] = bad_addr;
  ASSERT_EQ(YCPUTick(&cpu_, 0), Y_CPU_TICK_INVALID);

  // Force the original page's generation back to 0 without invalidating slot 0
  // (e.g. if slot 0 still held kProgramAddress with generation == 0, the stale
  // index entry for kProgramAddress would match generation 0 == 0).
  cpu_.code_page_generation[kProgramAddress >> Y_CPU_CODE_PAGE_SHIFT] = 0;
  PokeBehindTheCPUsBack(kProgramAddress, {kOpMovAlImm8, 0x55, kOpRet});
  RunAt(kProgramAddress);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX] & 0xFF, 0x55);
}

// Packed tag boundary values: all 20 address bits set (0xFFFFF), generation
// 255, and block-end both off (0xFFFFE) and on (0xFFFFF) must not interfere
// with one another on lookup, fall-through, or page invalidation.
TEST_F(DecodeCacheTest, PackedTagHandlesMaxAddressMaxGenerationAndBlockEnd) {
  memory_.assign(0x100000, 0);
  YCPUSetDirectDataWindow(&cpu_, memory_.data(), 0x100000);
  YCPUInvalidateInstructionFetchWindow(&cpu_);

  // CS=0xFFFF, IP=0x000E -> linear 0xFFFFE (INC AX), IP=0x000F -> 0xFFFFF
  // (INC BX, ends at the top of the 20-bit address space / page 2047).
  const uint32_t top_page = 0xFFFFFu >> Y_CPU_CODE_PAGE_SHIFT;
  cpu_.registers[Y_CPU_CS] = 0xFFFF;
  cpu_.code_page_generation[top_page] = 255;
  memory_[0xFFFFE] = kOpIncAx;
  memory_[0xFFFFF] = kOpIncBx;

  // Decode the 2-instruction block at generation 255: slot 0 has address
  // 0xFFFFE, generation 255, block_end false; slot 1 has address 0xFFFFF (all
  // 20 bits set), generation 255, block_end true.
  RunAt(0x000E);
  ASSERT_EQ(cpu_.decode_cache_head, 2u);
  EXPECT_EQ(YCPUGetDecodeCacheEntryAddress(&cache_[0]), 0xFFFFEu);
  EXPECT_EQ(YCPUGetDecodeCacheEntryGeneration(&cache_[0]), 255u);
  EXPECT_FALSE(YCPUIsDecodeCacheEntryBlockEnd(&cache_[0]));
  EXPECT_EQ(YCPUGetDecodeCacheEntryAddress(&cache_[1]), 0xFFFFFu);
  EXPECT_EQ(YCPUGetDecodeCacheEntryGeneration(&cache_[1]), 255u);
  EXPECT_TRUE(YCPUIsDecodeCacheEntryBlockEnd(&cache_[1]));

  // Overwrite memory behind the CPU's back and verify both entries hit cleanly
  // (one with block_end off, one with block_end on) at generation 255.
  memory_[0xFFFFE] = kOpNop;
  memory_[0xFFFFF] = kOpNop;
  RunAt(0x000E);
  EXPECT_EQ(cpu_.registers[Y_CPU_AX], 2u);
  RunAt(0x000F);
  EXPECT_EQ(cpu_.registers[Y_CPU_BX], 1u);

  // One more write wraps generation 255 -> 0 and invalidates page 2047.
  YCPUNotifyMemoryWrite(&cpu_, 0xFFFFF);
  EXPECT_EQ(cpu_.code_page_generation[top_page], 0u);
  RunAt(0x000F);
  // Now executes the poked NOP instead of the evicted INC BX.
  EXPECT_EQ(cpu_.registers[Y_CPU_BX], 1u);
}

}  // namespace
