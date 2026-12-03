// Lockstep tests verifying that every specialised instruction form produces
// results indistinguishable from the generic opcode-table path: registers,
// all 16 flag bits, memory contents, cycle count, internal interrupt / halt
// state, and decode-cache code-page write counts (code_page_generation and
// did_write_code_page).
//
// Each test runs the exact same instruction bytes from the exact same initial
// state twice: once through YCPUExecuteInstruction() (the generic reference
// path) and once through YCPUTick() (which classifies and runs specialised
// forms, tested both cold and on a warm decode-cache hit).

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "cpu.h"

namespace {

constexpr uint32_t kMemorySize = 0x20000;  // 128KB
constexpr uint32_t kNumCacheEntries = 64;
constexpr uint32_t kNumCacheIndexEntries = 64;
constexpr uint16_t kDefaultCS = 0x0100;
constexpr uint16_t kDefaultIP = 0x0200;
constexpr uint16_t kDefaultSS = 0x0200;
constexpr uint16_t kDefaultSP = 0x0400;

struct LockstepMachine {
  std::vector<uint8_t> memory;
  YCPUState cpu = {};
  YCPUDecodeCacheEntry cache[kNumCacheEntries] = {};
  uint16_t cache_index[kNumCacheIndexEntries] = {};
  bool interrupt_hint = false;

  LockstepMachine() : memory(kMemorySize, 0) {}

  void Init(bool with_direct_window) {
    cpu = YCPUState{};
    memset(cache, 0, sizeof(cache));
    memset(cache_index, 0, sizeof(cache_index));
    cpu.config.context = this;
    cpu.config.read_memory_byte = ReadMemoryByte;
    cpu.config.write_memory_byte = WriteMemoryByte;
    cpu.config.get_instruction_fetch_window = GetFetchWindow;
    cpu.config.interrupt_request_hint = &interrupt_hint;
    cpu.config.decode_cache = cache;
    cpu.config.decode_cache_index = cache_index;
    cpu.config.decode_cache_num_entries = kNumCacheEntries;
    cpu.config.decode_cache_index_num_entries = kNumCacheIndexEntries;
    YCPUInit(&cpu);
    if (with_direct_window) {
      YCPUSetDirectDataWindow(&cpu, memory.data(), kMemorySize);
    }
    cpu.registers[Y_CPU_CS] = kDefaultCS;
    cpu.registers[Y_CPU_IP] = kDefaultIP;
    cpu.registers[Y_CPU_SS] = kDefaultSS;
    cpu.registers[Y_CPU_SP] = kDefaultSP;
    cpu.registers[Y_CPU_DS] = 0x0300;
    cpu.registers[Y_CPU_ES] = 0x0400;
  }

  // Seed every code page generation to a non-zero value so that any memory
  // write (including stack writes) updates code_page_generation and
  // did_write_code_page identically on both paths.
  void SeedCodePageGenerations(uint8_t value = 1) {
    memset(cpu.code_page_generation, value, sizeof(cpu.code_page_generation));
    cpu.did_write_code_page = false;
  }

  static uint8_t ReadMemoryByte(YCPUState* cpu, uint32_t address) {
    auto* self = static_cast<LockstepMachine*>(cpu->config.context);
    return address < kMemorySize ? self->memory[address] : 0xFF;
  }

  static void WriteMemoryByte(YCPUState* cpu, uint32_t address, uint8_t value) {
    auto* self = static_cast<LockstepMachine*>(cpu->config.context);
    if (address < kMemorySize) {
      self->memory[address] = value;
    }
  }

  static void GetFetchWindow(YCPUState* cpu, uint32_t address) {
    auto* self = static_cast<LockstepMachine*>(cpu->config.context);
    if (address >= kMemorySize) {
      cpu->instruction_fetch_window.data = nullptr;
      return;
    }
    cpu->instruction_fetch_window.data = self->memory.data();
    cpu->instruction_fetch_window.start = 0;
    cpu->instruction_fetch_window.end = kMemorySize;
  }
};

using StateSetup = std::function<void(LockstepMachine&)>;

void LoadBytesAtCSIP(LockstepMachine& m, const std::vector<uint8_t>& bytes) {
  const uint32_t base =
      (((uint32_t)m.cpu.registers[Y_CPU_CS] << 4) + m.cpu.registers[Y_CPU_IP]) &
      0xFFFFFu;
  for (size_t i = 0; i < bytes.size(); ++i) {
    const uint32_t addr = (((uint32_t)m.cpu.registers[Y_CPU_CS] << 4) +
                           (uint16_t)(m.cpu.registers[Y_CPU_IP] + i)) &
                          0xFFFFFu;
    ASSERT_LT(addr, kMemorySize);
    m.memory[addr] = bytes[i];
  }
  (void)base;
}

void AssertStatesIdentical(
    const LockstepMachine& generic_m, const LockstepMachine& spec_m,
    uint16_t generic_cycles, uint16_t spec_cycles, const std::string& label) {
  for (int r = 0; r < Y_CPU_NUM_REGISTERS; ++r) {
    EXPECT_EQ(spec_m.cpu.registers[r], generic_m.cpu.registers[r])
        << label << ": register " << r << " mismatch";
  }
  EXPECT_EQ(spec_m.cpu.flags, generic_m.cpu.flags) << label << ": flags";
  EXPECT_EQ(spec_cycles, generic_cycles) << label << ": cycles";
  EXPECT_EQ(
      spec_m.cpu.has_pending_internal_interrupt,
      generic_m.cpu.has_pending_internal_interrupt)
      << label << ": has_pending_internal_interrupt";
  EXPECT_EQ(
      spec_m.cpu.pending_internal_interrupt_number,
      generic_m.cpu.pending_internal_interrupt_number)
      << label << ": pending_internal_interrupt_number";
  EXPECT_EQ(spec_m.cpu.is_halted, generic_m.cpu.is_halted)
      << label << ": is_halted";
  EXPECT_EQ(spec_m.cpu.did_write_code_page, generic_m.cpu.did_write_code_page)
      << label << ": did_write_code_page";
  EXPECT_EQ(
      memcmp(
          spec_m.cpu.code_page_generation, generic_m.cpu.code_page_generation,
          sizeof(spec_m.cpu.code_page_generation)),
      0)
      << label << ": code_page_generation mismatch";
  EXPECT_EQ(spec_m.memory, generic_m.memory) << label << ": memory mismatch";
}

// Runs one instruction through both the generic path (YCPUExecuteInstruction)
// and YCPUTick() (both cold and on a warm cache hit), with and without a direct
// data window, and asserts every observable state field matches identically.
void ExpectLockstep(
    const std::string& label, const std::vector<uint8_t>& bytes,
    const StateSetup& setup, bool expect_specialised = false,
    uint8_t initial_gen = 1) {
  for (int window_mode = 0; window_mode < 2; ++window_mode) {
    const bool with_window = (window_mode == 1);
    const std::string mode_label =
        label + (with_window ? " [direct]" : " [callback]");

    LockstepMachine generic_m;
    LockstepMachine spec_m;
    generic_m.Init(with_window);
    spec_m.Init(with_window);
    if (setup) {
      setup(generic_m);
      setup(spec_m);
    }
    LoadBytesAtCSIP(generic_m, bytes);
    LoadBytesAtCSIP(spec_m, bytes);
    generic_m.SeedCodePageGenerations(initial_gen);
    spec_m.SeedCodePageGenerations(initial_gen);

    // Reference execution through YCPUExecuteInstruction().
    YCPUInstruction instr = {};
    ASSERT_EQ(
        YCPUFetchNextInstruction(&generic_m.cpu, &instr), Y_CPU_FETCH_SUCCESS)
        << mode_label;
    if (expect_specialised) {
      EXPECT_NE(instr.form, 0u)
          << mode_label << ": expected a specialised form";
    }
    generic_m.cpu.pending_cycles = 0;
    generic_m.cpu.registers[Y_CPU_IP] += instr.size;
    YCPUAddCycles(&generic_m.cpu, instr.base_cycles);
    ASSERT_EQ(
        YCPUExecuteInstruction(&generic_m.cpu, &instr),
        Y_CPU_INSTRUCTION_EXECUTED)
        << mode_label;

    // Cold YCPUTick() execution (decodes into cache and executes via form).
    ASSERT_EQ(YCPUTick(&spec_m.cpu, 0), Y_CPU_TICK_EXECUTED) << mode_label;
    AssertStatesIdentical(
        generic_m, spec_m, generic_m.cpu.pending_cycles,
        spec_m.cpu.cycles_this_tick, mode_label + " (cold)");

    // Warm cache-hit execution: restore initial registers/flags/memory while
    // keeping spec_m's decode cache warm (as long as the instruction did not
    // overwrite its own code page).
    const uint32_t code_page =
        ((((uint32_t)kDefaultCS << 4) + kDefaultIP) >> Y_CPU_CODE_PAGE_SHIFT) &
        (Y_CPU_NUM_CODE_PAGES - 1);
    if (spec_m.cpu.code_page_generation[code_page] == initial_gen) {
      spec_m.memory.assign(kMemorySize, 0);
      spec_m.cpu.registers[Y_CPU_CS] = kDefaultCS;
      spec_m.cpu.registers[Y_CPU_IP] = kDefaultIP;
      spec_m.cpu.registers[Y_CPU_SS] = kDefaultSS;
      spec_m.cpu.registers[Y_CPU_SP] = kDefaultSP;
      spec_m.cpu.registers[Y_CPU_DS] = 0x0300;
      spec_m.cpu.registers[Y_CPU_ES] = 0x0400;
      spec_m.cpu.flags = Y_CPU_INITIAL_FLAGS;
      if (setup) {
        setup(spec_m);
      }
      LoadBytesAtCSIP(spec_m, bytes);
      spec_m.SeedCodePageGenerations(initial_gen);
      ASSERT_EQ(YCPUTick(&spec_m.cpu, 0), Y_CPU_TICK_EXECUTED) << mode_label;
      AssertStatesIdentical(
          generic_m, spec_m, generic_m.cpu.pending_cycles,
          spec_m.cpu.cycles_this_tick, mode_label + " (warm)");
    }
  }
}

class SpecialisedHandlerTest : public ::testing::Test {};

TEST_F(SpecialisedHandlerTest, GenericFallbackMatches) {
  // NOP (0x90) and CLC (0xF8) as baseline smoke checks.
  ExpectLockstep("nop", {0x90}, [](LockstepMachine& m) {
    m.cpu.registers[Y_CPU_AX] = 0x1234;
  });
  ExpectLockstep("clc", {0xF8}, [](LockstepMachine& m) {
    m.cpu.flags = Y_CPU_INITIAL_FLAGS | Y_CPU_CF;
  });
}

TEST_F(SpecialisedHandlerTest, JccUnsignedAndAliases) {
  const uint16_t flag_combos[] = {
      0,
      Y_CPU_OF,
      Y_CPU_CF,
      Y_CPU_ZF,
      Y_CPU_CF | Y_CPU_ZF,
      Y_CPU_SF,
      Y_CPU_PF,
      Y_CPU_OF | Y_CPU_CF | Y_CPU_ZF | Y_CPU_SF | Y_CPU_PF,
  };
  const uint8_t offsets[] = {0x00, 0x05, 0x7F, 0x80, 0xFE, 0xFF};
  for (uint8_t base : {uint8_t{0x60}, uint8_t{0x70}}) {
    for (uint8_t cc = 0; cc < 0x0C; ++cc) {
      const uint8_t op = (uint8_t)(base + cc);
      for (uint16_t flags : flag_combos) {
        for (uint8_t off : offsets) {
          ExpectLockstep(
              "jcc_u_" + std::to_string(op), {op, off},
              [flags](LockstepMachine& m) {
                m.cpu.flags = Y_CPU_INITIAL_FLAGS | flags;
              },
              true);
        }
      }
    }
  }
}

TEST_F(SpecialisedHandlerTest, JccSignedAndAliases) {
  const uint16_t flag_combos[] = {
      0,
      Y_CPU_SF,
      Y_CPU_OF,
      Y_CPU_ZF,
      Y_CPU_SF | Y_CPU_OF,
      Y_CPU_SF | Y_CPU_ZF,
      Y_CPU_OF | Y_CPU_ZF,
      Y_CPU_SF | Y_CPU_OF | Y_CPU_ZF,
  };
  for (uint8_t base : {uint8_t{0x60}, uint8_t{0x70}}) {
    for (uint8_t cc = 0x0C; cc < 0x10; ++cc) {
      const uint8_t op = (uint8_t)(base + cc);
      for (uint16_t flags : flag_combos) {
        ExpectLockstep(
            "jcc_s_" + std::to_string(op), {op, 0xF0},
            [flags](LockstepMachine& m) {
              m.cpu.flags = Y_CPU_INITIAL_FLAGS | flags;
            },
            true);
      }
    }
  }
}

TEST_F(SpecialisedHandlerTest, MovR16R16BothDirections) {
  for (uint8_t op : {uint8_t{0x89}, uint8_t{0x8B}}) {
    for (uint8_t reg = 0; reg < 8; ++reg) {
      for (uint8_t rm = 0; rm < 8; ++rm) {
        const uint8_t modrm = (uint8_t)(0xC0 | (reg << 3) | rm);
        ExpectLockstep(
            "mov_r16", {op, modrm},
            [](LockstepMachine& m) {
              for (int r = 0; r < 8; ++r) {
                m.cpu.registers[r] = (uint16_t)(0x1100 + r * 0x111);
              }
            },
            true);
      }
    }
  }
}

TEST_F(SpecialisedHandlerTest, MovR16Imm16) {
  for (uint8_t r = 0; r < 8; ++r) {
    ExpectLockstep(
        "mov_r16_imm16_" + std::to_string(r), {(uint8_t)(0xB8 + r), 0x34, 0x12},
        [](LockstepMachine& m) {
          for (int i = 0; i < 8; ++i) {
            m.cpu.registers[i] = (uint16_t)(0xAAAA + i);
          }
        },
        true);
  }
}

TEST_F(SpecialisedHandlerTest, PushAndPopR16) {
  // Include PUSH SP (8086 pushes decremented SP), POP SP, SP=0xFFFF wrap, and
  // code_page_generation wrap at 0xFE / 0xFF.
  for (uint8_t r = 0; r < 8; ++r) {
    for (uint16_t sp : {uint16_t{0x0400}, uint16_t{0x0001}, uint16_t{0x0000}}) {
      ExpectLockstep(
          "push_r16_" + std::to_string(r), {(uint8_t)(0x50 + r)},
          [sp](LockstepMachine& m) {
            for (int i = 0; i < 8; ++i) {
              m.cpu.registers[i] = (uint16_t)(0x2000 + i * 0x101);
            }
            m.cpu.registers[Y_CPU_SP] = sp;
          },
          true, 0xFE);
    }
    for (uint16_t sp : {uint16_t{0x0400}, uint16_t{0xFFFF}, uint16_t{0xFFFE}}) {
      ExpectLockstep(
          "pop_r16_" + std::to_string(r), {(uint8_t)(0x58 + r)},
          [sp](LockstepMachine& m) {
            for (int i = 0; i < 8; ++i) {
              m.cpu.registers[i] = (uint16_t)(0x3000 + i * 0x101);
            }
            m.cpu.registers[Y_CPU_SP] = sp;
            const uint32_t low = (((uint32_t)kDefaultSS << 4) + sp) & 0xFFFFFu;
            const uint32_t high =
                (((uint32_t)kDefaultSS << 4) + (uint16_t)(sp + 1)) & 0xFFFFFu;
            m.memory[low] = 0x78;
            m.memory[high] = 0x56;
          },
          true);
    }
  }
}

TEST_F(SpecialisedHandlerTest, AddSubCmpR16Simm8) {
  const uint16_t lhs_values[] = {0x0000, 0x0001, 0x000F, 0x007F,
                                 0x7FFF, 0x8000, 0xFFF0, 0xFFFF};
  const uint8_t imms[] = {0x00, 0x01, 0x0F, 0x7F, 0x80, 0xFF};
  for (uint8_t reg : {uint8_t{0}, uint8_t{5}, uint8_t{7}}) {
    for (uint8_t rm = 0; rm < 8; ++rm) {
      const uint8_t modrm = (uint8_t)(0xC0 | (reg << 3) | rm);
      for (uint16_t lhs : lhs_values) {
        for (uint8_t imm : imms) {
          ExpectLockstep(
              "grp1_simm8", {0x83, modrm, imm},
              [rm, lhs](LockstepMachine& m) {
                m.cpu.registers[rm] = lhs;
                m.cpu.flags = Y_CPU_INITIAL_FLAGS | Y_CPU_CF | Y_CPU_OF |
                              Y_CPU_ZF | Y_CPU_SF | Y_CPU_PF | Y_CPU_AF;
              },
              true);
        }
      }
    }
  }
}

TEST_F(SpecialisedHandlerTest, TestR8R8) {
  for (uint8_t reg = 0; reg < 8; ++reg) {
    for (uint8_t rm = 0; rm < 8; ++rm) {
      const uint8_t modrm = (uint8_t)(0xC0 | (reg << 3) | rm);
      ExpectLockstep(
          "test_r8_r8", {0x84, modrm},
          [](LockstepMachine& m) {
            m.cpu.registers[Y_CPU_AX] = 0x8000;
            m.cpu.registers[Y_CPU_CX] = 0x0F55;
            m.cpu.registers[Y_CPU_DX] = 0xFF03;
            m.cpu.registers[Y_CPU_BX] = 0x81AA;
            m.cpu.flags = Y_CPU_INITIAL_FLAGS | Y_CPU_CF | Y_CPU_OF;
          },
          true);
    }
  }
}

TEST_F(SpecialisedHandlerTest, CallRel16AndRet) {
  for (uint16_t rel : {uint16_t{0x0000}, uint16_t{0x0123}, uint16_t{0xFF00}}) {
    ExpectLockstep(
        "call_rel16", {0xE8, (uint8_t)(rel & 0xFF), (uint8_t)(rel >> 8)},
        [](LockstepMachine& m) { m.cpu.registers[Y_CPU_SP] = 0x0400; }, true,
        0xFF);
  }
  for (uint8_t op : {uint8_t{0xC1}, uint8_t{0xC3}}) {
    for (uint16_t sp : {uint16_t{0x0400}, uint16_t{0xFFFF}}) {
      ExpectLockstep(
          "ret_" + std::to_string(op), {op},
          [sp](LockstepMachine& m) {
            m.cpu.registers[Y_CPU_SP] = sp;
            const uint32_t low = (((uint32_t)kDefaultSS << 4) + sp) & 0xFFFFFu;
            const uint32_t high =
                (((uint32_t)kDefaultSS << 4) + (uint16_t)(sp + 1)) & 0xFFFFFu;
            m.memory[low] = 0xEF;
            m.memory[high] = 0xBE;
          },
          true);
    }
  }
}

TEST_F(SpecialisedHandlerTest, LoopAndJmpRel8) {
  for (uint16_t cx : {uint16_t{0}, uint16_t{1}, uint16_t{2}}) {
    for (uint8_t off : {uint8_t{0x00}, uint8_t{0x10}, uint8_t{0xF0}}) {
      ExpectLockstep(
          "loop", {0xE2, off},
          [cx](LockstepMachine& m) { m.cpu.registers[Y_CPU_CX] = cx; }, true);
    }
  }
  for (uint8_t off :
       {uint8_t{0x00}, uint8_t{0x7F}, uint8_t{0x80}, uint8_t{0xFE}}) {
    ExpectLockstep("jmp_rel8", {0xEB, off}, nullptr, true);
  }
}

void SeedMemoryPattern(LockstepMachine& m) {
  for (uint32_t i = 0; i < 64; ++i) {
    m.memory[(((uint32_t)0x0300 << 4) + 0x0100 + i) & 0xFFFFFu] =
        (uint8_t)(0xA0 + i);
    m.memory[(((uint32_t)0x0400 << 4) + 0x0100 + i) & 0xFFFFFu] =
        (uint8_t)(0x40 + i);
    m.memory[(((uint32_t)kDefaultSS << 4) + 0x0100 + i) & 0xFFFFFu] =
        (uint8_t)(0x70 + i);
  }
  // Seed bytes at offset 0xFFFE, 0xFFFF, 0x0000, 0x0001 in DS and ES for wrap
  // checks.
  for (uint16_t seg : {uint16_t{0x0300}, uint16_t{0x0400}, kDefaultSS}) {
    m.memory[(((uint32_t)seg << 4) + 0xFFFE) & 0xFFFFFu] = 0x11;
    m.memory[(((uint32_t)seg << 4) + 0xFFFF) & 0xFFFFFu] = 0x22;
    m.memory[(((uint32_t)seg << 4) + 0x0000) & 0xFFFFFu] = 0x33;
    m.memory[(((uint32_t)seg << 4) + 0x0001) & 0xFFFFFu] = 0x44;
  }
}

TEST_F(SpecialisedHandlerTest, MovAxMoffs) {
  const std::vector<std::vector<uint8_t>> prefixes = {
      {}, {0x26}, {0x2E}, {0x36}, {0x3E}};
  for (const auto& pfx : prefixes) {
    for (uint16_t off : {uint16_t{0x0104}, uint16_t{0xFFFF}}) {
      std::vector<uint8_t> bytes = pfx;
      bytes.push_back(0xA1);
      bytes.push_back((uint8_t)(off & 0xFF));
      bytes.push_back((uint8_t)(off >> 8));
      ExpectLockstep(
          "mov_ax_moffs", bytes,
          [](LockstepMachine& m) {
            SeedMemoryPattern(m);
            m.cpu.registers[Y_CPU_AX] = 0xBEEF;
          },
          true);
    }
  }
}

TEST_F(SpecialisedHandlerTest, MovRegMemWordAndByte) {
  // Addressing modes: [BX+SI] (mod=0 rm=0), [BP+disp8] (mod=1 rm=6),
  // [disp16] (mod=0 rm=6), [BX+disp16] (mod=2 rm=7).
  const std::vector<std::vector<uint8_t>> eas = {
      {0x00},              // [BX+SI]
      {0x46, 0x04},        // [BP+4]
      {0x06, 0x06, 0x01},  // [0x0106]
      {0x87, 0xFF, 0xFF},  // [BX-1] (wraps when BX=0)
  };
  for (uint8_t op :
       {uint8_t{0x8B}, uint8_t{0x89}, uint8_t{0x8A}, uint8_t{0x88}}) {
    for (uint8_t reg = 0; reg < 8; ++reg) {
      for (const auto& ea : eas) {
        for (uint8_t pfx : {uint8_t{0x00}, uint8_t{0x26}}) {
          std::vector<uint8_t> bytes;
          if (pfx != 0) {
            bytes.push_back(pfx);
          }
          bytes.push_back(op);
          bytes.push_back((uint8_t)(ea[0] | (reg << 3)));
          for (size_t i = 1; i < ea.size(); ++i) {
            bytes.push_back(ea[i]);
          }
          ExpectLockstep(
              "mov_rm_" + std::to_string(op), bytes,
              [](LockstepMachine& m) {
                SeedMemoryPattern(m);
                m.cpu.registers[Y_CPU_AX] = 0x1234;
                m.cpu.registers[Y_CPU_CX] = 0x5678;
                m.cpu.registers[Y_CPU_DX] = 0x9ABC;
                m.cpu.registers[Y_CPU_BX] = 0x0000;
                m.cpu.registers[Y_CPU_BP] = 0x0102;
                m.cpu.registers[Y_CPU_SI] = 0x0108;
                m.cpu.registers[Y_CPU_DI] = 0x0110;
              },
              true, 0xFE);
        }
      }
    }
  }
}

TEST_F(SpecialisedHandlerTest, MovSregM16) {
  for (uint8_t reg = 0; reg < 8; ++reg) {
    for (uint16_t off : {uint16_t{0x0104}, uint16_t{0xFFFF}}) {
      std::vector<uint8_t> bytes = {
          0x8E, (uint8_t)(0x06 | (reg << 3)), (uint8_t)(off & 0xFF),
          (uint8_t)(off >> 8)};
      ExpectLockstep(
          "mov_sreg_m16_" + std::to_string(reg), bytes,
          [](LockstepMachine& m) { SeedMemoryPattern(m); }, true);
    }
  }
}

TEST_F(SpecialisedHandlerTest, MovMemImmWordAndByte) {
  // Include non-zero REG bits (8086 ignores REG on 0xC6/0xC7) and 0xFFFF wrap.
  for (uint8_t reg : {uint8_t{0}, uint8_t{5}}) {
    for (uint16_t off : {uint16_t{0x0104}, uint16_t{0xFFFF}}) {
      ExpectLockstep(
          "mov_m16_imm16",
          {0x26, 0xC7, (uint8_t)(0x06 | (reg << 3)), (uint8_t)(off & 0xFF),
           (uint8_t)(off >> 8), 0xAD, 0xDE},
          [](LockstepMachine& m) { SeedMemoryPattern(m); }, true, 0xFE);
      ExpectLockstep(
          "mov_m8_imm8",
          {0x36, 0xC6, (uint8_t)(0x06 | (reg << 3)), (uint8_t)(off & 0xFF),
           (uint8_t)(off >> 8), 0x5A},
          [](LockstepMachine& m) { SeedMemoryPattern(m); }, true, 0xFF);
    }
  }
}

TEST_F(SpecialisedHandlerTest, LoadSegmentPtrAndLea) {
  for (uint8_t op : {uint8_t{0xC4}, uint8_t{0xC5}}) {
    // Include reg == BX with [BX] (reg overlaps EA), and offset wraps at
    // 0xFFFE and 0xFFFF.
    for (uint16_t bx : {uint16_t{0x0104}, uint16_t{0xFFFE}, uint16_t{0xFFFF}}) {
      ExpectLockstep(
          "load_seg_ptr_" + std::to_string(op), {op, 0x1F},  // reg=BX, [BX]
          [bx](LockstepMachine& m) {
            SeedMemoryPattern(m);
            m.cpu.registers[Y_CPU_BX] = bx;
          },
          true);
      ExpectLockstep(
          "load_seg_ptr_es_" + std::to_string(op),
          {0x26, op, 0x37},  // ES:, reg=SI, [BX]
          [bx](LockstepMachine& m) {
            SeedMemoryPattern(m);
            m.cpu.registers[Y_CPU_BX] = bx;
          },
          true);
    }
  }
  // LEA across addressing modes and with segment override (must not read mem).
  ExpectLockstep(
      "lea_bx_si_disp8", {0x8D, 0x40, 0xFE},  // LEA AX, [BX+SI-2]
      [](LockstepMachine& m) {
        m.cpu.registers[Y_CPU_BX] = 0x1234;
        m.cpu.registers[Y_CPU_SI] = 0x0010;
      },
      true);
  ExpectLockstep(
      "lea_es_bp_disp16",
      {0x26, 0x8D, 0xAE, 0x34, 0x12},  // ES: LEA BP,[BP+1234]
      [](LockstepMachine& m) { m.cpu.registers[Y_CPU_BP] = 0xF000; }, true);
}

TEST_F(SpecialisedHandlerTest, PushPopSregPushMemAndRetf) {
  for (uint8_t op :
       {uint8_t{0x06}, uint8_t{0x0E}, uint8_t{0x16}, uint8_t{0x1E}}) {
    for (uint16_t sp : {uint16_t{0x0400}, uint16_t{0x0001}}) {
      ExpectLockstep(
          "push_sreg_" + std::to_string(op), {op},
          [sp](LockstepMachine& m) { m.cpu.registers[Y_CPU_SP] = sp; }, true,
          0xFE);
    }
  }
  for (uint8_t op :
       {uint8_t{0x07}, uint8_t{0x0F}, uint8_t{0x17}, uint8_t{0x1F}}) {
    for (uint16_t sp : {uint16_t{0x0400}, uint16_t{0xFFFF}}) {
      ExpectLockstep(
          "pop_sreg_" + std::to_string(op), {op},
          [sp](LockstepMachine& m) {
            m.cpu.registers[Y_CPU_SP] = sp;
            const uint32_t low = (((uint32_t)kDefaultSS << 4) + sp) & 0xFFFFFu;
            const uint32_t high =
                (((uint32_t)kDefaultSS << 4) + (uint16_t)(sp + 1)) & 0xFFFFFu;
            m.memory[low] = 0x12;
            m.memory[high] = 0x05;
          },
          true);
    }
  }
  // PUSH m16: REG 6 and undocumented alias REG 7, including SS:[SP-2] aliasing
  // and offset/SP wraps.
  for (uint8_t reg : {uint8_t{6}, uint8_t{7}}) {
    for (uint16_t off :
         {uint16_t{0x0104}, uint16_t{0x03FE}, uint16_t{0xFFFF}}) {
      ExpectLockstep(
          "push_m16_" + std::to_string(reg),
          {0x36, 0xFF, (uint8_t)(0x06 | (reg << 3)), (uint8_t)(off & 0xFF),
           (uint8_t)(off >> 8)},
          [](LockstepMachine& m) {
            SeedMemoryPattern(m);
            m.cpu.registers[Y_CPU_SP] = 0x0400;
            m.memory[(((uint32_t)kDefaultSS << 4) + 0x03FE) & 0xFFFFFu] = 0x77;
            m.memory[(((uint32_t)kDefaultSS << 4) + 0x03FF) & 0xFFFFFu] = 0x88;
          },
          true, 0xFE);
    }
  }
  // RETF (0xCB) and undocumented alias 0xC9.
  for (uint8_t op : {uint8_t{0xC9}, uint8_t{0xCB}}) {
    for (uint16_t sp : {uint16_t{0x0400}, uint16_t{0xFFFE}, uint16_t{0xFFFF}}) {
      ExpectLockstep(
          "retf_" + std::to_string(op), {op},
          [sp](LockstepMachine& m) {
            m.cpu.registers[Y_CPU_SP] = sp;
            for (uint16_t i = 0; i < 4; ++i) {
              const uint32_t addr =
                  (((uint32_t)kDefaultSS << 4) + (uint16_t)(sp + i)) & 0xFFFFFu;
              m.memory[addr] = (uint8_t)(0x10 + i * 0x11);
            }
          },
          true);
    }
  }
}

TEST_F(SpecialisedHandlerTest, AluCmpAndIncMemForms) {
  const uint16_t word_vals[] = {0x0000, 0x0001, 0x000F, 0x7FFF, 0x8000, 0xFFFF};
  for (uint16_t mem_v : word_vals) {
    for (uint16_t reg_v :
         {uint16_t{0x0000}, uint16_t{0x0001}, uint16_t{0x7FFF},
          uint16_t{0x8001}}) {
      const auto setup_word = [mem_v, reg_v](LockstepMachine& m) {
        m.cpu.registers[Y_CPU_AX] = reg_v;
        m.cpu.registers[Y_CPU_CX] = reg_v;
        m.cpu.registers[Y_CPU_BX] = 0x0104;
        m.cpu.flags = Y_CPU_INITIAL_FLAGS | Y_CPU_CF | Y_CPU_OF | Y_CPU_AF;
        const uint32_t addr = (((uint32_t)0x0300 << 4) + 0x0104) & 0xFFFFFu;
        m.memory[addr] = (uint8_t)(mem_v & 0xFF);
        m.memory[addr + 1] = (uint8_t)(mem_v >> 8);
      };
      // SUB AX, [BX] (0x2B), ADD CX, [BX] (0x03), CMP AX, [BX] (0x3B),
      // CMP [BX], CX (0x39).
      ExpectLockstep("sub_r16_m16", {0x2B, 0x07}, setup_word, true);
      ExpectLockstep("add_r16_m16", {0x03, 0x0F}, setup_word, true);
      ExpectLockstep("cmp_r16_m16", {0x3B, 0x07}, setup_word, true);
      ExpectLockstep("cmp_m16_r16", {0x39, 0x0F}, setup_word, true);
    }
    // CMP word [BX], simm8 (0x83 /7) and INC word [BX] (0xFF /0).
    for (uint8_t imm :
         {uint8_t{0x00}, uint8_t{0x01}, uint8_t{0x7F}, uint8_t{0x80},
          uint8_t{0xFF}}) {
      ExpectLockstep(
          "cmp_m16_simm8", {0x83, 0x3F, imm},
          [mem_v](LockstepMachine& m) {
            m.cpu.registers[Y_CPU_BX] = 0x0104;
            const uint32_t addr = (((uint32_t)0x0300 << 4) + 0x0104) & 0xFFFFFu;
            m.memory[addr] = (uint8_t)(mem_v & 0xFF);
            m.memory[addr + 1] = (uint8_t)(mem_v >> 8);
          },
          true);
    }
    for (uint16_t cf : {uint16_t{0}, (uint16_t)Y_CPU_CF}) {
      ExpectLockstep(
          "inc_m16", {0xFF, 0x07},
          [mem_v, cf](LockstepMachine& m) {
            m.cpu.registers[Y_CPU_BX] = 0x0104;
            m.cpu.flags = Y_CPU_INITIAL_FLAGS | cf;
            const uint32_t addr = (((uint32_t)0x0300 << 4) + 0x0104) & 0xFFFFFu;
            m.memory[addr] = (uint8_t)(mem_v & 0xFF);
            m.memory[addr + 1] = (uint8_t)(mem_v >> 8);
          },
          true, 0xFE);
    }
  }
  // Byte CMP forms: CMP r8, m8 (0x3A), CMP m8, r8 (0x38),
  // CMP m8, imm8 (0x80 /7 and 0x82 /7).
  const uint8_t byte_vals[] = {0x00, 0x01, 0x0F, 0x7F, 0x80, 0xFF};
  for (uint8_t mem_v : byte_vals) {
    for (uint8_t reg_v :
         {uint8_t{0x00}, uint8_t{0x01}, uint8_t{0x7F}, uint8_t{0x80}}) {
      const auto setup_byte = [mem_v, reg_v](LockstepMachine& m) {
        m.cpu.registers[Y_CPU_AX] = (uint16_t)(((uint16_t)reg_v << 8) | reg_v);
        m.cpu.registers[Y_CPU_BX] = 0x0104;
        m.memory[(((uint32_t)0x0300 << 4) + 0x0104) & 0xFFFFFu] = mem_v;
      };
      // reg=4 (AH) and reg=0 (AL).
      ExpectLockstep("cmp_r8_m8_ah", {0x3A, 0x27}, setup_byte, true);
      ExpectLockstep("cmp_m8_r8_al", {0x38, 0x07}, setup_byte, true);
      ExpectLockstep("cmp_m8_imm8_80", {0x80, 0x3F, reg_v}, setup_byte, true);
      ExpectLockstep("cmp_m8_imm8_82", {0x82, 0x3F, reg_v}, setup_byte, true);
    }
  }
}

TEST_F(SpecialisedHandlerTest, LodswAndStosw) {
  for (uint16_t df : {uint16_t{0}, (uint16_t)Y_CPU_DF}) {
    for (uint16_t idx :
         {uint16_t{0x0104}, uint16_t{0x0000}, uint16_t{0xFFFF}}) {
      // Non-REP LODSW with default DS and ES override.
      for (const auto& bytes :
           std::vector<std::vector<uint8_t>>{{0xAD}, {0x26, 0xAD}}) {
        ExpectLockstep(
            "lodsw", bytes,
            [df, idx](LockstepMachine& m) {
              SeedMemoryPattern(m);
              m.cpu.flags = Y_CPU_INITIAL_FLAGS | df;
              m.cpu.registers[Y_CPU_SI] = idx;
              m.cpu.registers[Y_CPU_AX] = 0xBEEF;
            },
            true);
      }
      // Non-REP STOSW with default ES and DS override (override must be
      // ignored for ES:DI).
      for (const auto& bytes :
           std::vector<std::vector<uint8_t>>{{0xAB}, {0x3E, 0xAB}}) {
        ExpectLockstep(
            "stosw", bytes,
            [df, idx](LockstepMachine& m) {
              SeedMemoryPattern(m);
              m.cpu.flags = Y_CPU_INITIAL_FLAGS | df;
              m.cpu.registers[Y_CPU_DI] = idx;
              m.cpu.registers[Y_CPU_AX] = 0xCAFE;
            },
            true, 0xFE);
      }
    }
  }
  // REP LODSW / REP STOSW must stay on the generic path and still match.
  ExpectLockstep(
      "rep_lodsw_generic", {0xF3, 0xAD},
      [](LockstepMachine& m) {
        SeedMemoryPattern(m);
        m.cpu.registers[Y_CPU_SI] = 0x0104;
        m.cpu.registers[Y_CPU_CX] = 3;
      },
      false);
  ExpectLockstep(
      "rep_stosw_generic", {0xF3, 0xAB},
      [](LockstepMachine& m) {
        SeedMemoryPattern(m);
        m.cpu.registers[Y_CPU_DI] = 0x0104;
        m.cpu.registers[Y_CPU_AX] = 0x4321;
        m.cpu.registers[Y_CPU_CX] = 3;
      },
      false);
}

}  // namespace
