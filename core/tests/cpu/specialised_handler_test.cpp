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

// ============================================================================
// Paged-memory lockstep tests
// ============================================================================
//
// Exercises the resident-frame fast paths and fault/straddle/bounds fallbacks
// for specialised byte and word memory forms. Frames are mapped out of page
// order and backing storage holds distinct sentinel bytes for resident pages so
// that any skipped RESIDENT/DIRTY check, wrong frame arithmetic, or missing
// page-straddle check causes an immediate mismatch against the generic path.

constexpr uint32_t kPagedPageShift = 8;
constexpr uint32_t kPagedPageSize = 1u << kPagedPageShift;  // 256 bytes
constexpr uint32_t kPagedStart = 0x02000;
constexpr uint32_t kPagedNumPages = 64;  // 0x02000..0x05FFF (16KB)
constexpr uint32_t kPagedSize = kPagedNumPages * kPagedPageSize;
constexpr uint32_t kPagedNumFrames = 16;

struct PagedLockstepMachine {
  std::vector<uint8_t> backing;
  std::vector<uint8_t> frames;
  uint16_t page_table[kPagedNumPages] = {};
  uint16_t next_free_frame = 0;
  uint32_t read_callbacks = 0;
  uint32_t write_callbacks = 0;

  YCPUState cpu = {};
  YCPUDecodeCacheEntry cache[kNumCacheEntries] = {};
  uint16_t cache_index[kNumCacheIndexEntries] = {};
  bool interrupt_hint = false;

  PagedLockstepMachine()
      : backing(kMemorySize, 0),
        frames(kPagedNumFrames * kPagedPageSize, 0xDD) {}

  void Init() {
    cpu = YCPUState{};
    memset(cache, 0, sizeof(cache));
    memset(cache_index, 0, sizeof(cache_index));
    memset(page_table, 0, sizeof(page_table));
    backing.assign(kMemorySize, 0);
    frames.assign(kPagedNumFrames * kPagedPageSize, 0xDD);
    next_free_frame = 0;
    read_callbacks = 0;
    write_callbacks = 0;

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

    // Direct data window stays closed (end=0) so every data access goes through
    // the paged data window or callbacks.
    YCPUPagedDataWindow paged = {};
    paged.pages = page_table;
    paged.frames = frames.data();
    paged.start = kPagedStart;
    paged.size = kPagedSize;
    paged.page_shift = kPagedPageShift;
    cpu.paged_data_window = paged;

    cpu.registers[Y_CPU_CS] = kDefaultCS;  // 0x01000: outside paged window
    cpu.registers[Y_CPU_IP] = kDefaultIP;
    cpu.registers[Y_CPU_SS] = kDefaultSS;  // 0x02000: inside paged window
    cpu.registers[Y_CPU_SP] = kDefaultSP;  // 0x02400
    cpu.registers[Y_CPU_DS] = 0x0300;      // 0x03000: inside paged window
    cpu.registers[Y_CPU_ES] = 0x0400;      // 0x04000: inside paged window

    // Map specific pages in non-identity frame order:
    //   DS+0x0000 (0x03000, page 16) -> frame 5, RESIDENT | DIRTY
    //   DS+0x0100 (0x03100, page 17) -> frame 2, RESIDENT (clean)
    //   DS+0x0200 (0x03200, page 18) -> non-resident (only in backing)
    //   DS+0x0300 (0x03300, page 19) -> frame 7, RESIDENT | DIRTY
    //   ES+0x0000 (0x04000, page 32) -> frame 4, RESIDENT | DIRTY
    //   ES+0x0100 (0x04100, page 33) -> frame 1, RESIDENT (clean)
    //   SS+0x0300 (0x02300, page 3)  -> frame 6, RESIDENT | DIRTY
    //   SS+0x0400 (0x02400, page 4)  -> frame 3, RESIDENT | DIRTY
    MapResidentPage(0x03000, 5, /*is_dirty=*/true, 0x10);
    MapResidentPage(0x03100, 2, /*is_dirty=*/false, 0x40);
    // Page at 0x03200 stays non-resident; seed backing with distinct values.
    for (uint32_t i = 0; i < kPagedPageSize; ++i) {
      backing[0x03200 + i] = (uint8_t)(0x80 + (i & 0x3F));
    }
    MapResidentPage(0x03300, 7, /*is_dirty=*/true, 0xA0);
    MapResidentPage(0x04000, 4, /*is_dirty=*/true, 0x20);
    MapResidentPage(0x04100, 1, /*is_dirty=*/false, 0x60);
    MapResidentPage(0x02300, 6, /*is_dirty=*/true, 0x30);
    MapResidentPage(0x02400, 3, /*is_dirty=*/true, 0x50);
    next_free_frame = 8;

    // Seed addresses outside the paged window (below 0x02000 and above 0x05FFF)
    // for out-of-window fallback checks.
    for (uint32_t i = 0; i < 16; ++i) {
      backing[0x00500 + i] = (uint8_t)(0xC0 + i);
      backing[0x07000 + i] = (uint8_t)(0x90 + i);
    }
  }

  void MapResidentPage(
      uint32_t linear_base, uint16_t frame, bool is_dirty, uint8_t seed) {
    const uint32_t page = (linear_base - kPagedStart) >> kPagedPageShift;
    page_table[page] =
        (uint16_t)(Y_CPU_PAGED_DATA_RESIDENT |
                   (is_dirty ? Y_CPU_PAGED_DATA_DIRTY : 0) | frame);
    for (uint32_t i = 0; i < kPagedPageSize; ++i) {
      frames[frame * kPagedPageSize + i] = (uint8_t)(seed + (i & 0x3F));
      // Deliberately fill backing with 0xEE so bypassing the frame is caught.
      backing[linear_base + i] = 0xEE;
    }
  }

  void SeedCodePageGenerations(uint8_t value = 1) {
    memset(cpu.code_page_generation, value, sizeof(cpu.code_page_generation));
    cpu.did_write_code_page = false;
  }

  uint8_t* FaultPage(uint32_t page, bool is_write) {
    uint16_t entry = page_table[page];
    if (!(entry & Y_CPU_PAGED_DATA_RESIDENT)) {
      const uint16_t frame = next_free_frame++;
      EXPECT_LT(frame, kPagedNumFrames);
      memcpy(
          &frames[frame * kPagedPageSize],
          &backing[kPagedStart + page * kPagedPageSize], kPagedPageSize);
      entry = (uint16_t)(Y_CPU_PAGED_DATA_RESIDENT | frame);
    }
    if (is_write) {
      entry |= Y_CPU_PAGED_DATA_DIRTY;
    }
    page_table[page] = entry;
    const uint16_t frame = entry & Y_CPU_PAGED_DATA_FRAME_MASK;
    return &frames[frame * kPagedPageSize];
  }

  // Returns the flat logical memory image (resident frames overlaid onto
  // backing storage) so paged execution can also be checked against a
  // callback-only machine with no paged data window.
  std::vector<uint8_t> LogicalMemory() const {
    std::vector<uint8_t> flat = backing;
    for (uint32_t page = 0; page < kPagedNumPages; ++page) {
      const uint16_t entry = page_table[page];
      if (entry & Y_CPU_PAGED_DATA_RESIDENT) {
        const uint16_t frame = entry & Y_CPU_PAGED_DATA_FRAME_MASK;
        memcpy(
            &flat[kPagedStart + page * kPagedPageSize],
            &frames[frame * kPagedPageSize], kPagedPageSize);
      }
    }
    return flat;
  }

  static uint8_t ReadMemoryByte(YCPUState* cpu, uint32_t address) {
    auto* self = static_cast<PagedLockstepMachine*>(cpu->config.context);
    ++self->read_callbacks;
    if (address >= kPagedStart && address < kPagedStart + kPagedSize) {
      const uint32_t offset = address - kPagedStart;
      const uint32_t page = offset >> kPagedPageShift;
      uint8_t* frame = self->FaultPage(page, /*is_write=*/false);
      return frame[offset & (kPagedPageSize - 1)];
    }
    return address < kMemorySize ? self->backing[address] : 0xFF;
  }

  static void WriteMemoryByte(YCPUState* cpu, uint32_t address, uint8_t value) {
    auto* self = static_cast<PagedLockstepMachine*>(cpu->config.context);
    ++self->write_callbacks;
    if (address >= kPagedStart && address < kPagedStart + kPagedSize) {
      const uint32_t offset = address - kPagedStart;
      const uint32_t page = offset >> kPagedPageShift;
      uint8_t* frame = self->FaultPage(page, /*is_write=*/true);
      frame[offset & (kPagedPageSize - 1)] = value;
      return;
    }
    if (address < kMemorySize) {
      self->backing[address] = value;
    }
  }

  static void GetFetchWindow(YCPUState* cpu, uint32_t address) {
    auto* self = static_cast<PagedLockstepMachine*>(cpu->config.context);
    if (address >= kPagedStart) {
      cpu->instruction_fetch_window.data = nullptr;
      return;
    }
    cpu->instruction_fetch_window.data = self->backing.data();
    cpu->instruction_fetch_window.start = 0;
    cpu->instruction_fetch_window.end = kPagedStart;
  }
};

using PagedSetup = std::function<void(PagedLockstepMachine&)>;

void LoadPagedBytesAtCSIP(
    PagedLockstepMachine& m, const std::vector<uint8_t>& bytes) {
  for (size_t i = 0; i < bytes.size(); ++i) {
    const uint32_t addr = (((uint32_t)m.cpu.registers[Y_CPU_CS] << 4) +
                           (uint16_t)(m.cpu.registers[Y_CPU_IP] + i)) &
                          0xFFFFFu;
    ASSERT_LT(addr, kPagedStart);
    m.backing[addr] = bytes[i];
  }
}

void ExpectPagedLockstep(
    const std::string& label, const std::vector<uint8_t>& bytes,
    const PagedSetup& setup, uint32_t expected_read_callbacks,
    uint32_t expected_write_callbacks, uint8_t initial_gen = 1) {
  PagedLockstepMachine generic_m;
  PagedLockstepMachine spec_m;
  generic_m.Init();
  spec_m.Init();
  if (setup) {
    setup(generic_m);
    setup(spec_m);
  }
  LoadPagedBytesAtCSIP(generic_m, bytes);
  LoadPagedBytesAtCSIP(spec_m, bytes);
  generic_m.SeedCodePageGenerations(initial_gen);
  spec_m.SeedCodePageGenerations(initial_gen);

  YCPUInstruction instr = {};
  ASSERT_EQ(
      YCPUFetchNextInstruction(&generic_m.cpu, &instr), Y_CPU_FETCH_SUCCESS)
      << label;
  ASSERT_NE(instr.form, 0u) << label << ": expected specialised form";
  generic_m.cpu.pending_cycles = 0;
  generic_m.cpu.registers[Y_CPU_IP] += instr.size;
  YCPUAddCycles(&generic_m.cpu, instr.base_cycles);
  ASSERT_EQ(
      YCPUExecuteInstruction(&generic_m.cpu, &instr),
      Y_CPU_INSTRUCTION_EXECUTED)
      << label;

  // Independent flat-memory reference (no paged window, callbacks only) so
  // bugs in the shared YCPU*PagedMemory* helpers cannot hide behind both paged
  // paths failing identically.
  LockstepMachine flat_m;
  flat_m.Init(/*with_direct_window=*/false);
  flat_m.memory = spec_m.LogicalMemory();
  for (int r = 0; r < Y_CPU_NUM_REGISTERS; ++r) {
    flat_m.cpu.registers[r] = spec_m.cpu.registers[r];
  }
  flat_m.cpu.flags = spec_m.cpu.flags;
  flat_m.SeedCodePageGenerations(initial_gen);
  YCPUInstruction flat_instr = {};
  ASSERT_EQ(
      YCPUFetchNextInstruction(&flat_m.cpu, &flat_instr), Y_CPU_FETCH_SUCCESS)
      << label;
  flat_m.cpu.pending_cycles = 0;
  flat_m.cpu.registers[Y_CPU_IP] += flat_instr.size;
  YCPUAddCycles(&flat_m.cpu, flat_instr.base_cycles);
  ASSERT_EQ(
      YCPUExecuteInstruction(&flat_m.cpu, &flat_instr),
      Y_CPU_INSTRUCTION_EXECUTED)
      << label;

  ASSERT_EQ(YCPUTick(&spec_m.cpu, 0), Y_CPU_TICK_EXECUTED) << label;

  for (int r = 0; r < Y_CPU_NUM_REGISTERS; ++r) {
    EXPECT_EQ(spec_m.cpu.registers[r], generic_m.cpu.registers[r])
        << label << ": register " << r;
    EXPECT_EQ(spec_m.cpu.registers[r], flat_m.cpu.registers[r])
        << label << ": register " << r << " vs flat";
  }
  EXPECT_EQ(spec_m.cpu.flags, generic_m.cpu.flags) << label << ": flags";
  EXPECT_EQ(spec_m.cpu.flags, flat_m.cpu.flags) << label << ": flags vs flat";
  EXPECT_EQ(spec_m.cpu.cycles_this_tick, generic_m.cpu.pending_cycles)
      << label << ": cycles";
  EXPECT_EQ(spec_m.cpu.cycles_this_tick, flat_m.cpu.pending_cycles)
      << label << ": cycles vs flat";
  EXPECT_EQ(spec_m.LogicalMemory(), flat_m.memory)
      << label << ": logical memory vs flat";
  EXPECT_EQ(spec_m.read_callbacks, expected_read_callbacks)
      << label << ": read_callbacks";
  EXPECT_EQ(spec_m.write_callbacks, expected_write_callbacks)
      << label << ": write_callbacks";
  EXPECT_EQ(spec_m.read_callbacks, generic_m.read_callbacks)
      << label << ": read_callbacks vs generic";
  EXPECT_EQ(spec_m.write_callbacks, generic_m.write_callbacks)
      << label << ": write_callbacks vs generic";
  EXPECT_EQ(spec_m.frames, generic_m.frames) << label << ": frames";
  EXPECT_EQ(spec_m.backing, generic_m.backing) << label << ": backing";
  EXPECT_EQ(
      memcmp(
          spec_m.page_table, generic_m.page_table, sizeof(spec_m.page_table)),
      0)
      << label << ": page_table";
  EXPECT_EQ(spec_m.cpu.did_write_code_page, generic_m.cpu.did_write_code_page)
      << label << ": did_write_code_page";
  EXPECT_EQ(
      memcmp(
          spec_m.cpu.code_page_generation, generic_m.cpu.code_page_generation,
          sizeof(spec_m.cpu.code_page_generation)),
      0)
      << label << ": code_page_generation";
}

TEST_F(SpecialisedHandlerTest, PagedByteReadForms) {
  // Offsets inside DS=0x0300:
  //   0x0010 -> page 16 (resident dirty)  -> 0 callbacks
  //   0x0110 -> page 17 (resident clean)  -> 0 callbacks
  //   0x0210 -> page 18 (non-resident)    -> 1 read callback
  struct Case {
    const char* name;
    uint16_t ds;
    uint16_t bx;
    uint32_t read_cbs;
  };
  const Case cases[] = {
      {"resident_dirty", 0x0300, 0x0010, 0},
      {"resident_clean", 0x0300, 0x0110, 0},
      {"non_resident", 0x0300, 0x0210, 1},
      {"below_window", 0x0050, 0x0004, 1},
      {"above_window", 0x0700, 0x0004, 1},
  };
  for (const auto& c : cases) {
    const auto setup = [c](PagedLockstepMachine& m) {
      m.cpu.registers[Y_CPU_DS] = c.ds;
      m.cpu.registers[Y_CPU_BX] = c.bx;
      m.cpu.registers[Y_CPU_AX] = 0x55AA;
    };
    // MOV AL, [BX] (0x8A), CMP AH, [BX] (0x3A), CMP [BX], AL (0x38),
    // CMP byte [BX], imm8 (0x80 /7 and 0x82 /7).
    ExpectPagedLockstep(
        std::string("mov_r8_m8_") + c.name, {0x8A, 0x07}, setup, c.read_cbs, 0);
    ExpectPagedLockstep(
        std::string("cmp_r8_m8_") + c.name, {0x3A, 0x27}, setup, c.read_cbs, 0);
    ExpectPagedLockstep(
        std::string("cmp_m8_r8_") + c.name, {0x38, 0x07}, setup, c.read_cbs, 0);
    ExpectPagedLockstep(
        std::string("cmp_m8_imm8_80_") + c.name, {0x80, 0x3F, 0x42}, setup,
        c.read_cbs, 0);
    ExpectPagedLockstep(
        std::string("cmp_m8_imm8_82_") + c.name, {0x82, 0x3F, 0x42}, setup,
        c.read_cbs, 0);
  }
}

TEST_F(SpecialisedHandlerTest, PagedByteWriteForms) {
  // Resident dirty -> 0 write callbacks; resident clean, non-resident, and
  // outside-window must all fault through write_memory_byte (1 write callback).
  struct Case {
    const char* name;
    uint16_t ds;
    uint16_t bx;
    uint32_t write_cbs;
  };
  const Case cases[] = {
      {"resident_dirty", 0x0300, 0x0010, 0},
      {"resident_clean", 0x0300, 0x0110, 1},
      {"non_resident", 0x0300, 0x0210, 1},
      {"below_window", 0x0050, 0x0004, 1},
      {"above_window", 0x0700, 0x0004, 1},
  };
  for (const auto& c : cases) {
    const auto setup = [c](PagedLockstepMachine& m) {
      m.cpu.registers[Y_CPU_DS] = c.ds;
      m.cpu.registers[Y_CPU_BX] = c.bx;
      m.cpu.registers[Y_CPU_AX] = 0x7733;
    };
    // MOV [BX], AL (0x88) and MOV byte [BX], imm8 (0xC6), with
    // code_page_generation at 0xFF to check wrap invalidation too.
    ExpectPagedLockstep(
        std::string("mov_m8_r8_") + c.name, {0x88, 0x07}, setup, 0, c.write_cbs,
        0xFF);
    ExpectPagedLockstep(
        std::string("mov_m8_imm8_") + c.name, {0xC6, 0x07, 0x5A}, setup, 0,
        c.write_cbs, 0xFF);
  }
}

TEST_F(SpecialisedHandlerTest, PagedWordReadAndWriteForms) {
  // Word reads:
  //   0x0010: resident dirty (0 read cbs)
  //   0x0110: resident clean (0 read cbs)
  //   0x0210: non-resident (2 read cbs on fallback: low byte faults page in,
  //           high byte hits resident page in YCPUReadRawMemoryByte -> 1 cb)
  //   0x00FF: straddles page 16 (dirty) -> page 17 (clean) (0 read cbs: both
  //           single-byte reads hit their resident frames)
  //   0x01FF: straddles page 17 (clean) -> page 18 (non-resident) (1 read cb)
  //   0x0700:0x0004: outside paged window (2 read cbs)
  struct ReadCase {
    const char* name;
    uint16_t ds;
    uint16_t bx;
    uint32_t read_cbs;
  };
  const ReadCase read_cases[] = {
      {"resident_dirty", 0x0300, 0x0010, 0},
      {"resident_clean", 0x0300, 0x0110, 0},
      {"non_resident", 0x0300, 0x0210, 1},
      {"straddle_resident", 0x0300, 0x00FF, 0},
      {"straddle_non_resident", 0x0300, 0x01FF, 1},
      {"outside_window", 0x0700, 0x0004, 2},
  };
  for (const auto& c : read_cases) {
    const auto setup = [c](PagedLockstepMachine& m) {
      m.cpu.registers[Y_CPU_DS] = c.ds;
      m.cpu.registers[Y_CPU_BX] = c.bx;
      m.cpu.registers[Y_CPU_SI] = c.bx;
      m.cpu.registers[Y_CPU_AX] = 0x1234;
    };
    // MOV r16, [BX] (0x8B), SUB AX, [BX] (0x2B), MOV AX, [moffs] (0xA1),
    // LODSW (0xAD).
    ExpectPagedLockstep(
        std::string("mov_r16_m16_") + c.name, {0x8B, 0x07}, setup, c.read_cbs,
        0);
    ExpectPagedLockstep(
        std::string("sub_r16_m16_") + c.name, {0x2B, 0x07}, setup, c.read_cbs,
        0);
    ExpectPagedLockstep(
        std::string("mov_ax_moffs_") + c.name,
        {0xA1, (uint8_t)(c.bx & 0xFF), (uint8_t)(c.bx >> 8)}, setup, c.read_cbs,
        0);
    ExpectPagedLockstep(
        std::string("lodsw_") + c.name, {0xAD}, setup, c.read_cbs, 0);
  }

  // Word writes:
  //   0x0010: resident dirty (0 write cbs)
  //   0x0110: resident clean -> fallback byte 0 faults & sets DIRTY, byte 1
  //           hits resident dirty frame (1 write cb)
  //   0x0210: non-resident -> fallback byte 0 faults & sets RESIDENT|DIRTY,
  //           byte 1 hits frame (1 write cb)
  //   0x00FF: straddles page 16 (dirty) -> page 17 (clean): byte 0 hits frame,
  //           byte 1 faults clean page 17 (1 write cb)
  //   0x02FF: straddles page 18 (non-resident) -> page 19 (dirty): byte 0
  //           faults page 18, byte 1 hits frame 7 (1 write cb)
  //   0x0700:0x0004: outside paged window (2 write cbs)
  struct WriteCase {
    const char* name;
    uint16_t seg;
    uint16_t off;
    uint32_t write_cbs;
  };
  const WriteCase write_cases[] = {
      {"resident_dirty", 0x0300, 0x0010, 0},
      {"resident_clean", 0x0300, 0x0110, 1},
      {"non_resident", 0x0300, 0x0210, 1},
      {"straddle_dirty_to_clean", 0x0300, 0x00FF, 1},
      {"straddle_nonres_to_dirty", 0x0300, 0x02FF, 1},
      {"outside_window", 0x0700, 0x0004, 2},
  };
  for (const auto& c : write_cases) {
    const auto setup = [c](PagedLockstepMachine& m) {
      m.cpu.registers[Y_CPU_DS] = c.seg;
      m.cpu.registers[Y_CPU_ES] = c.seg;
      m.cpu.registers[Y_CPU_BX] = c.off;
      m.cpu.registers[Y_CPU_DI] = c.off;
      m.cpu.registers[Y_CPU_AX] = 0xBEEF;
    };
    // MOV [BX], AX (0x89), MOV word [BX], imm16 (0xC7), STOSW (0xAB).
    ExpectPagedLockstep(
        std::string("mov_m16_r16_") + c.name, {0x89, 0x07}, setup, 0,
        c.write_cbs, 0xFE);
    ExpectPagedLockstep(
        std::string("mov_m16_imm16_") + c.name, {0xC7, 0x07, 0x34, 0x12}, setup,
        0, c.write_cbs, 0xFE);
    ExpectPagedLockstep(
        std::string("stosw_") + c.name, {0xAB}, setup, 0, c.write_cbs, 0xFE);
  }

  // Word RMW (INC word [BX], 0xFF /0) on resident clean page: read hits frame
  // (0 read cbs), write faults clean page (1 write cb).
  ExpectPagedLockstep(
      "inc_m16_resident_clean", {0xFF, 0x07},
      [](PagedLockstepMachine& m) {
        m.cpu.registers[Y_CPU_DS] = 0x0300;
        m.cpu.registers[Y_CPU_BX] = 0x0110;
      },
      0, 1, 0xFE);

  // Segment wrap (offset 0xFFFF -> 0x0000) in paged memory: DS=0x0201 ->
  // 0x02010 + 0xFFFF = 0x1200F (outside window, 1 cb) and 0x02010 + 0x0000 =
  // 0x02010 (page 0, non-resident -> 1 cb).
  ExpectPagedLockstep(
      "mov_r16_m16_paged_seg_wrap", {0x8B, 0x07},
      [](PagedLockstepMachine& m) {
        m.cpu.registers[Y_CPU_DS] = 0x0201;
        m.cpu.registers[Y_CPU_BX] = 0xFFFF;
      },
      2, 0);
  ExpectPagedLockstep(
      "mov_m16_r16_paged_seg_wrap", {0x89, 0x07},
      [](PagedLockstepMachine& m) {
        m.cpu.registers[Y_CPU_DS] = 0x0201;
        m.cpu.registers[Y_CPU_BX] = 0xFFFF;
        m.cpu.registers[Y_CPU_AX] = 0xCAFE;
      },
      0, 2, 0xFE);
}

TEST_F(SpecialisedHandlerTest, RegRegWordAluForms) {
  const uint8_t opcodes[] = {
      0x01, 0x03,  // ADD r16, r16
      0x29, 0x2B,  // SUB r16, r16
      0x39, 0x3B,  // CMP r16, r16
      0x09, 0x0B,  // OR r16, r16
      0x31, 0x33,  // XOR r16, r16
      0x11, 0x13,  // ADC r16, r16
      0x19, 0x1B,  // SBB r16, r16
  };
  const uint16_t pairs[][2] = {
      {0x0000, 0x0000}, {0x7FFF, 0x0001}, {0x8000, 0x8000},
      {0x1234, 0x5678}, {0xFFFF, 0x0001},
  };
  for (uint8_t op : opcodes) {
    for (const auto& p : pairs) {
      for (uint16_t cf : {(uint16_t)0, (uint16_t)Y_CPU_CF}) {
        // mod=3, reg=AX(0), rm=BX(3) -> 0xC3; and reg=rm=AX -> 0xC0.
        for (uint8_t modrm : {0xC3, 0xC0}) {
          ExpectLockstep(
              "alu_r16_" + std::to_string(op), {op, modrm},
              [p, cf](LockstepMachine& m) {
                m.cpu.registers[Y_CPU_AX] = p[0];
                m.cpu.registers[Y_CPU_BX] = p[1];
                m.cpu.flags = (uint16_t)(0x0002 | cf);
              });
        }
      }
    }
  }
}

TEST_F(SpecialisedHandlerTest, RegRegByteAndMovForms) {
  // ADD, XOR, MOV r8, r8 in both directions across all low/high register pairs,
  // including same-register and low/high halves of the same word register.
  const uint8_t byte_ops[] = {0x00, 0x02, 0x30, 0x32, 0x88, 0x8A};
  // modrm: (AL, BH) 0xC7, (AH, BL) 0xE3, (CL, DL) 0xCA, (CH, DH) 0xEE,
  // (DH, DH) 0xF6, (AL, AH) 0xC4.
  const uint8_t modrms[] = {0xC7, 0xE3, 0xCA, 0xEE, 0xF6, 0xC4};
  for (uint8_t op : byte_ops) {
    for (uint8_t modrm : modrms) {
      ExpectLockstep(
          "byte_r8_" + std::to_string(op), {op, modrm}, [](LockstepMachine& m) {
            m.cpu.registers[Y_CPU_AX] = 0x7F81;
            m.cpu.registers[Y_CPU_BX] = 0x807F;
            m.cpu.registers[Y_CPU_CX] = 0xAA55;
            m.cpu.registers[Y_CPU_DX] = 0x3C91;
            m.cpu.flags = 0x0002 | Y_CPU_CF | Y_CPU_OF;
          });
    }
  }

  // MOV r8, imm8 (0xB0..0xB7) for all 8 byte registers.
  for (uint8_t i = 0; i < 8; ++i) {
    ExpectLockstep(
        "mov_r8_imm8_" + std::to_string(i),
        {(uint8_t)(0xB0 + i), (uint8_t)(0x37 + i * 0x11)},
        [](LockstepMachine& m) {
          m.cpu.registers[Y_CPU_AX] = 0x1122;
          m.cpu.registers[Y_CPU_CX] = 0x3344;
          m.cpu.registers[Y_CPU_DX] = 0x5566;
          m.cpu.registers[Y_CPU_BX] = 0x7788;
        });
  }

  // MOV Sreg, r16 (0x8E mod=3) and MOV r16, Sreg (0x8C mod=3), including
  // reg=4..7 aliases wrapping mod 4.
  for (uint8_t sreg = 0; sreg < 8; ++sreg) {
    const uint8_t modrm = (uint8_t)(0xC0 | (sreg << 3) | 3);  // rm=BX
    ExpectLockstep(
        "mov_sreg_r16_" + std::to_string(sreg), {0x8E, modrm},
        [](LockstepMachine& m) { m.cpu.registers[Y_CPU_BX] = 0x2345; });
    ExpectLockstep(
        "mov_r16_sreg_" + std::to_string(sreg), {0x8C, modrm},
        [](LockstepMachine& m) {
          m.cpu.registers[Y_CPU_ES] = 0x1111;
          m.cpu.registers[Y_CPU_SS] = 0x2222;
          m.cpu.registers[Y_CPU_DS] = 0x3333;
          m.cpu.registers[Y_CPU_BX] = 0x0000;
        });
  }
}

TEST_F(SpecialisedHandlerTest, ImmediateAndAccumulatorAluForms) {
  // CMP AL, imm8 (0x3C), TEST AL, imm8 (0xA8), CMP r8, imm8 (0x80/0x82 /7).
  for (uint8_t imm : {0x00, 0x01, 0x7F, 0x80, 0xFF}) {
    const auto setup = [](LockstepMachine& m) {
      m.cpu.registers[Y_CPU_AX] = 0xAA80;
      m.cpu.registers[Y_CPU_BX] = 0x7F55;
      m.cpu.flags = 0x0002 | Y_CPU_CF | Y_CPU_OF;
    };
    ExpectLockstep("cmp_al_imm8", {0x3C, imm}, setup);
    ExpectLockstep("test_al_imm8", {0xA8, imm}, setup);
    // 0x80 /7 rm=BH (mod=3 reg=7 rm=7 -> 0xFF) and 0x82 /7 rm=BL (0xFB).
    ExpectLockstep("cmp_r8_imm8_80", {0x80, 0xFF, imm}, setup);
    ExpectLockstep("cmp_r8_imm8_82", {0x82, 0xFB, imm}, setup);
  }

  // CMP AX, imm16 (0x3D) and ADD AX, imm16 (0x05).
  for (uint16_t imm : {0x0000, 0x0001, 0x7FFF, 0x8000, 0xFFFF}) {
    const auto setup = [](LockstepMachine& m) {
      m.cpu.registers[Y_CPU_AX] = 0x8000;
      m.cpu.flags = 0x0002 | Y_CPU_CF;
    };
    const uint8_t lo = (uint8_t)(imm & 0xFF);
    const uint8_t hi = (uint8_t)(imm >> 8);
    ExpectLockstep("cmp_ax_imm16", {0x3D, lo, hi}, setup);
    ExpectLockstep("add_ax_imm16", {0x05, lo, hi}, setup);
  }

  // ADC r16, simm8 (0x83 /2) and SBB r16, simm8 (0x83 /3).
  for (uint8_t imm : {0x00, 0x01, 0x7F, 0x80, 0xFF}) {
    for (uint16_t cf : {(uint16_t)0, (uint16_t)Y_CPU_CF}) {
      const auto setup = [cf](LockstepMachine& m) {
        m.cpu.registers[Y_CPU_DX] = 0x7FFF;
        m.cpu.flags = (uint16_t)(0x0002 | cf);
      };
      // mod=3, reg=2 (ADC), rm=DX(2) -> 0xD2; reg=3 (SBB), rm=DX(2) -> 0xDA.
      ExpectLockstep("adc_r16_simm8", {0x83, 0xD2, imm}, setup);
      ExpectLockstep("sbb_r16_simm8", {0x83, 0xDA, imm}, setup);
    }
  }
}

TEST_F(SpecialisedHandlerTest, IncDecXchgCbwFlagsAndControlForms) {
  // INC r16 (0x40..0x47) and DEC r16 (0x48..0x4F) preserve CF.
  for (uint8_t i = 0; i < 8; ++i) {
    for (uint16_t val : {0x0000, 0x7FFF, 0x8000, 0xFFFF}) {
      for (uint16_t cf : {(uint16_t)0, (uint16_t)Y_CPU_CF}) {
        const auto setup = [i, val, cf](LockstepMachine& m) {
          m.cpu.registers[i] = val;
          m.cpu.flags = (uint16_t)(0x0002 | cf);
        };
        ExpectLockstep("inc_r16", {(uint8_t)(0x40 + i)}, setup);
        ExpectLockstep("dec_r16", {(uint8_t)(0x48 + i)}, setup);
      }
    }
  }

  // XCHG AX, r16 (0x90..0x97, including 0x90 NOP).
  for (uint8_t i = 0; i < 8; ++i) {
    ExpectLockstep(
        "xchg_ax_r16_" + std::to_string(i), {(uint8_t)(0x90 + i)},
        [i](LockstepMachine& m) {
          m.cpu.registers[Y_CPU_AX] = 0x1234;
          m.cpu.registers[i] = 0xABCD;
        });
  }

  // XCHG r8, r8 (0x86 mod=3): distinct low/high regs and same reg.
  for (uint8_t modrm : {0xC7, 0xE3, 0xC0}) {
    ExpectLockstep("xchg_r8_r8", {0x86, modrm}, [](LockstepMachine& m) {
      m.cpu.registers[Y_CPU_AX] = 0x1234;
      m.cpu.registers[Y_CPU_BX] = 0x5678;
    });
  }

  // CBW (0x98) with positive and negative AL.
  for (uint16_t ax : {0xAB00, 0xAB7F, 0x1280, 0x12FF}) {
    ExpectLockstep("cbw", {0x98}, [ax](LockstepMachine& m) {
      m.cpu.registers[Y_CPU_AX] = ax;
    });
  }

  // CLC, STC, CLI, STI, CLD, STD (0xF8..0xFD).
  for (uint8_t op = 0xF8; op <= 0xFD; ++op) {
    for (uint16_t flags :
         {(uint16_t)0x0002,
          (uint16_t)(0x0002 | Y_CPU_CF | Y_CPU_IF | Y_CPU_DF)}) {
      ExpectLockstep(
          "flag_op_" + std::to_string(op), {op},
          [flags](LockstepMachine& m) { m.cpu.flags = flags; });
    }
  }

  // PUSHF (0x9C) and POPF (0x9D, with TF=0 and TF=1).
  ExpectLockstep("pushf", {0x9C}, [](LockstepMachine& m) {
    m.cpu.flags = 0x0002 | Y_CPU_CF | Y_CPU_ZF | Y_CPU_IF | Y_CPU_DF | Y_CPU_OF;
  });
  for (uint16_t popped_flags :
       {(uint16_t)0x0000, (uint16_t)0xFFFF, (uint16_t)(0x0002 | Y_CPU_TF)}) {
    ExpectLockstep("popf", {0x9D}, [popped_flags](LockstepMachine& m) {
      const uint32_t sp_addr = (((uint32_t)m.cpu.registers[Y_CPU_SS] << 4) +
                                m.cpu.registers[Y_CPU_SP]) &
                               0xFFFFFu;
      m.memory[sp_addr] = (uint8_t)(popped_flags & 0xFF);
      m.memory[sp_addr + 1] = (uint8_t)(popped_flags >> 8);
    });
  }

  // Verify POPF setting TF=1 stops a multi-instruction run immediately so the
  // following instruction runs on the next tick and traps.
  {
    LockstepMachine m;
    m.Init(/*with_direct_window=*/true);
    const uint32_t sp_addr = (((uint32_t)m.cpu.registers[Y_CPU_SS] << 4) +
                              m.cpu.registers[Y_CPU_SP]) &
                             0xFFFFFu;
    const uint16_t tf_flags = 0x0002 | Y_CPU_TF;
    m.memory[sp_addr] = (uint8_t)(tf_flags & 0xFF);
    m.memory[sp_addr + 1] = (uint8_t)(tf_flags >> 8);
    // POPF; INC AX; INC AX
    LoadBytesAtCSIP(m, {0x9D, 0x40, 0x40});
    m.cpu.registers[Y_CPU_AX] = 0;
    ASSERT_EQ(YCPUTick(&m.cpu, 100), Y_CPU_TICK_EXECUTED);
    // Must stop right after POPF (1 instruction retired, AX still 0, TF set).
    EXPECT_EQ(YCPUNumInstructionsRetired(&m.cpu), 1u);
    EXPECT_EQ(m.cpu.registers[Y_CPU_AX], 0u);
    EXPECT_TRUE(YCPUGetFlag(&m.cpu, Y_CPU_TF));
  }

  // CALL far (0x9A) and JMP rel16 (0xE9).
  ExpectLockstep("call_far", {0x9A, 0x34, 0x12, 0x78, 0x56}, nullptr);
  ExpectLockstep("jmp_rel16_fwd", {0xE9, 0x10, 0x00}, nullptr);
  ExpectLockstep("jmp_rel16_back", {0xE9, 0xF0, 0xFF}, nullptr);
}

TEST_F(SpecialisedHandlerTest, ShiftRotateNotAndMulForms) {
  const uint16_t word_vals[] = {0x0000, 0x0001, 0x4000, 0x8000, 0xC000, 0xFFFF};
  // Exercise multiple 16-bit registers: AX(0), CX(1), DX(2), BP(5), DI(7).
  const uint8_t word_regs[] = {0, 1, 2, 5, 7};
  for (uint8_t r16 : word_regs) {
    for (uint16_t val : word_vals) {
      for (uint16_t cf : {(uint16_t)0, (uint16_t)Y_CPU_CF}) {
        const auto setup = [r16, val, cf](LockstepMachine& m) {
          m.cpu.registers[r16] = val;
          m.cpu.flags = (uint16_t)(0x0002 | cf);
        };
        // 0xD1 mod=3: reg=4 (SHL), reg=5 (SHR), reg=2 (RCL).
        ExpectLockstep("shl_r16_1", {0xD1, (uint8_t)(0xE0 | r16)}, setup);
        ExpectLockstep("shr_r16_1", {0xD1, (uint8_t)(0xE8 | r16)}, setup);
        ExpectLockstep("rcl_r16_1", {0xD1, (uint8_t)(0xD0 | r16)}, setup);
        // 0xF7 mod=3 reg=2 (NOT).
        ExpectLockstep("not_r16", {0xF7, (uint8_t)(0xD0 | r16)}, setup);
      }
    }
  }

  const uint8_t byte_vals[] = {0x00, 0x01, 0x40, 0x80, 0xC0, 0xFF};
  // Exercise low and high byte registers: AL(0), DL(2), BL(3), AH(4), CH(5),
  // BH(7), leaving the sibling half non-zero so half-register writes are
  // checked too.
  const uint8_t byte_regs[] = {0, 2, 3, 4, 5, 7};
  for (uint8_t r8 : byte_regs) {
    for (uint8_t val : byte_vals) {
      for (uint16_t cf : {(uint16_t)0, (uint16_t)Y_CPU_CF}) {
        const auto setup = [r8, val, cf](LockstepMachine& m) {
          m.cpu.registers[r8 & 3] =
              r8 < 4 ? (uint16_t)(0xA500u | val)
                     : (uint16_t)(((uint16_t)val << 8) | 0x5Au);
          m.cpu.flags = (uint16_t)(0x0002 | cf);
        };
        // 0xD0 mod=3: reg=4 (SHL), reg=5 (SHR).
        ExpectLockstep("shl_r8_1", {0xD0, (uint8_t)(0xE0 | r8)}, setup);
        ExpectLockstep("shr_r8_1", {0xD0, (uint8_t)(0xE8 | r8)}, setup);
      }
    }
  }

  // Confirm 0xD0 /6 and 0xD1 /6 (undocumented SETMO) stay on generic form.
  for (uint8_t op : {uint8_t{0xD0}, uint8_t{0xD1}}) {
    LockstepMachine m;
    m.Init(/*with_direct_window=*/true);
    LoadBytesAtCSIP(m, {op, 0xF1});
    YCPUInstruction instr = {};
    ASSERT_EQ(YCPUFetchNextInstruction(&m.cpu, &instr), Y_CPU_FETCH_SUCCESS);
    EXPECT_EQ(instr.form, 0u);
  }

  // MUL r16 (0xF7 mod=3 reg=4), including AX and DX operand aliasing.
  const uint16_t mul_pairs[][2] = {
      {0x0000, 0x1234},
      {0x0010, 0x0020},
      {0x1000, 0x0020},
      {0xFFFF, 0xFFFF},
  };
  for (const auto& p : mul_pairs) {
    for (uint8_t rm : {uint8_t{0}, uint8_t{2}, uint8_t{3}}) {
      ExpectLockstep(
          "mul_r16_" + std::to_string(rm), {0xF7, (uint8_t)(0xE0 | rm)},
          [p](LockstepMachine& m) {
            m.cpu.registers[Y_CPU_AX] = p[0];
            m.cpu.registers[Y_CPU_BX] = p[1];
            m.cpu.registers[Y_CPU_DX] = p[1];
          });
    }
  }

  // IMUL m16 (0xF7 mod=0 reg=5 rm=[BX] -> 0x2F), direct, callback, and paged.
  const int16_t imul_pairs[][2] = {
      {0, 123}, {10, -20}, {-100, -200}, {30000, 2}, {-32768, -1},
  };
  for (const auto& p : imul_pairs) {
    ExpectLockstep("imul_m16", {0xF7, 0x2F}, [p](LockstepMachine& m) {
      m.cpu.registers[Y_CPU_AX] = (uint16_t)p[0];
      m.cpu.registers[Y_CPU_BX] = 0x0100;
      m.cpu.registers[Y_CPU_DX] = 0x9999;
      const uint32_t addr =
          (((uint32_t)m.cpu.registers[Y_CPU_DS] << 4) + 0x0100u) & 0xFFFFFu;
      m.memory[addr] = (uint8_t)((uint16_t)p[1] & 0xFF);
      m.memory[addr + 1] = (uint8_t)((uint16_t)p[1] >> 8);
    });
  }
  // IMUL m16 over paged memory (resident dirty, straddling, and non-resident).
  ExpectPagedLockstep(
      "imul_m16_paged_resident", {0xF7, 0x2F},
      [](PagedLockstepMachine& m) {
        m.cpu.registers[Y_CPU_DS] = 0x0300;
        m.cpu.registers[Y_CPU_BX] = 0x0010;
        m.cpu.registers[Y_CPU_AX] = 0xFFFE;
      },
      0, 0);
  ExpectPagedLockstep(
      "imul_m16_paged_straddle", {0xF7, 0x2F},
      [](PagedLockstepMachine& m) {
        m.cpu.registers[Y_CPU_DS] = 0x0300;
        m.cpu.registers[Y_CPU_BX] = 0x01FF;
        m.cpu.registers[Y_CPU_AX] = 0x0123;
      },
      1, 0);
}

}  // namespace
