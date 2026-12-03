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

}  // namespace
