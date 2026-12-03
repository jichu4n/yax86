#include <gtest/gtest.h>

#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

#include "./test_helpers.h"
#include "cpu.h"

using namespace std;

// Helper function to test decoding a sequence of assembly instructions.
vector<YCPUInstruction> TestFetchInstructions(
    const string& name, const string& asm_code) {
  CPUTestHelper cpu_test_helper(4 * 1024);
  size_t machine_code_size =
      cpu_test_helper.AssembleAndLoadProgram(name, asm_code);
  YCPUState* cpu = &cpu_test_helper.cpu_;
  uint16_t* ip = &cpu->registers[Y_CPU_IP];

  // Fetch instructions until we reach the end of the machine code
  cout << ">> Reading encoded instructions:" << endl;
  vector<YCPUInstruction> instructions;
  while (*ip < kCOMFileLoadOffset + machine_code_size) {
    YCPUInstruction instruction;
    auto status = YCPUFetchNextInstruction(cpu, &instruction);
    if (status != Y_CPU_FETCH_SUCCESS) {
      throw runtime_error(
          "Failed to fetch instruction at IP: " + to_string(*ip) +
          ", status: " + to_string(status));
    }
    instructions.push_back(instruction);
    cout << "  " << instruction << endl;
    *ip += instruction.size;
  }

  return instructions;
}

class FetchNextInstructionTest : public ::testing::Test {
 protected:
  void SetUp() override {}
};

// Test assembling a simple MOV instruction.
TEST_F(FetchNextInstructionTest, CanAssembleAndReadBackMachineCode) {
  auto machine_code = Assemble("assemble-test", "mov ax, 0x1234");
  EXPECT_EQ(machine_code, (vector<uint8_t>{0xb8, 0x34, 0x12}));
}

// Test fetching a single MOV instruction.
TEST_F(FetchNextInstructionTest, FetchSingleMOVInstruction) {
  auto instructions = TestFetchInstructions("fetch-test", "mov ax, 0x1234");
  ASSERT_EQ(instructions.size(), 1);
  EXPECT_EQ(instructions[0].opcode, 0xb8);  // MOV AX, imm16
  EXPECT_EQ(instructions[0].size, 3);
  EXPECT_EQ(instructions[0].immediate, 0x1234);
}

// Test fetching a sequence of simple MOV instructions.
TEST_F(FetchNextInstructionTest, FetchMultipleMOVInstructions) {
  auto instructions = TestFetchInstructions(
      "fetch-multiple-test", "mov ax, 0x1234\nmov bx, 0x5678");
  ASSERT_EQ(instructions.size(), 2);

  EXPECT_EQ(instructions[0].opcode, 0xb8);  // MOV AX, imm16
  EXPECT_EQ(instructions[0].size, 3);
  EXPECT_EQ(instructions[0].immediate, 0x1234);

  EXPECT_EQ(instructions[1].opcode, 0xbb);  // MOV BX, imm16
  EXPECT_EQ(instructions[1].size, 3);
  EXPECT_EQ(instructions[1].immediate, 0x5678);
}

// Test fetching a variety of MOV instructions with different source /
// destinations and immediate sizes.
TEST_F(FetchNextInstructionTest, FetchMOVInstructions) {
  auto instructions = TestFetchInstructions(
      "fetch-mov-test",
      // MOV r16, imm16
      "mov ax, 0x1234\n"
      // MOV r8, imm8
      "mov bl, 0x56\n"
      // MOV r16, r16
      "mov cx, dx\n"
      // MOV r8, r8
      "mov dh, al\n"
      // MOV [r16], r16
      "mov [bx], ax\n"
      // MOV [r16+disp8], r8
      "mov [si+2], cl\n"
      // MOV r16, [r16+disp16]
      "mov bp, [di+0x1234]\n"
      // MOV [disp16], r16
      "mov [0x5678], dx\n"
      // MOV byte [r16], imm8
      "mov byte [bp], 0x12\n"
      // MOV word [r16+r16], imm16
      "mov word [bx+si], 0x3456\n"
      // MOV sreg, r16
      "mov es, ax\n"
      // MOV r16, sreg
      "mov bx, ds");

  ASSERT_EQ(instructions.size(), 12);
}

// Test fetching a sequence of instructions with prefixes.
TEST_F(FetchNextInstructionTest, FetchInstructionsWithPrefixes) {
  auto instructions = TestFetchInstructions(
      "fetch-prefixes-test",
      // REP prefix
      "rep movsb\n"
      // REPNE prefix
      "repne movsb\n"
      // LOCK prefix
      "lock add [bx], ax\n"
      // Multiple prefixes
      "rep lock mov ds, [bx]\n"
      // CS segment override prefix
      "cs mov ax, [bx]\n"
      // ES segment override prefix with REP
      "rep es mov ax, [bx]\n"
      // SS segment override prefix with REPNE
      "repne ss mov ax, [bx]\n"
      // DS segment override prefix with LOCK
      "lock ds mov ax, [bx]\n");

  ASSERT_EQ(instructions.size(), 8);

  // Verify what the prefixes of an instruction resolved to. Prefixes are
  // decoded into fields, so this checks what each one selected rather than
  // which byte encoded it - and the fields are order independent, which the
  // raw bytes were not. A LOCK prefix selects nothing, so the encoded size is
  // what shows it was consumed rather than mistaken for an opcode; every case
  // checks it for that reason.
  auto VerifyPrefixes = [](const YCPUInstruction& inst, uint8_t size,
                           uint8_t segment_override,
                           uint8_t repetition_prefix) {
    EXPECT_EQ(inst.size, size);
    EXPECT_EQ(YCPUGetInstructionSegmentOverride(&inst), segment_override);
    EXPECT_EQ(YCPUGetInstructionRepetitionPrefix(&inst), repetition_prefix);
  };

  // REP prefix - f3 a4
  VerifyPrefixes(
      instructions[0], 2, Y_CPU_NO_SEGMENT_OVERRIDE, Y_CPU_PREFIX_REP);
  // REPNE prefix - f2 a4
  VerifyPrefixes(
      instructions[1], 2, Y_CPU_NO_SEGMENT_OVERRIDE, Y_CPU_PREFIX_REPNZ);
  // LOCK prefix - f0 01 07 - consumed, but selects nothing
  VerifyPrefixes(instructions[2], 3, Y_CPU_NO_SEGMENT_OVERRIDE, 0);
  // Multiple prefixes (LOCK + REP) - f0 f3 8e 1f
  VerifyPrefixes(
      instructions[3], 4, Y_CPU_NO_SEGMENT_OVERRIDE, Y_CPU_PREFIX_REP);
  // CS segment override prefix - 2e 8b 07
  VerifyPrefixes(instructions[4], 3, Y_CPU_CS, 0);
  // ES segment override prefix with REP - 26 f3 8b 07
  VerifyPrefixes(instructions[5], 4, Y_CPU_ES, Y_CPU_PREFIX_REP);
  // SS segment override prefix with REPNE - 36 f2 8b 07
  VerifyPrefixes(instructions[6], 4, Y_CPU_SS, Y_CPU_PREFIX_REPNZ);
  // DS segment override prefix with LOCK - 3e f0 8b 07
  VerifyPrefixes(instructions[7], 4, Y_CPU_DS, 0);
}

// The 8086 accepts any number of prefixes, so more than the two a compiler
// would emit must decode rather than being rejected. A later prefix of the
// same kind wins, as on hardware.
TEST_F(FetchNextInstructionTest, FetchAcceptsMoreThanTwoPrefixes) {
  CPUTestHelper helper;
  // LOCK ES: SS: REP MOVSB - four prefixes, two of them segment overrides.
  helper.LoadCOM(
      {Y_CPU_PREFIX_LOCK, Y_CPU_PREFIX_ES, Y_CPU_PREFIX_SS, Y_CPU_PREFIX_REP,
       0xA4, 0x90});
  YCPUInstruction instruction;
  ASSERT_EQ(
      YCPUFetchNextInstruction(&helper.cpu_, &instruction),
      Y_CPU_FETCH_SUCCESS);
  EXPECT_EQ(instruction.opcode, 0xA4);
  EXPECT_EQ(instruction.size, 5);
  // SS came after ES, so it is the override that took effect.
  EXPECT_EQ(YCPUGetInstructionSegmentOverride(&instruction), Y_CPU_SS);
  EXPECT_EQ(YCPUGetInstructionRepetitionPrefix(&instruction), Y_CPU_PREFIX_REP);
}

// A run of prefix bytes must not fetch forever. The bound is whatever still
// leaves the whole encoding addressable by YCPUInstruction.size.
TEST_F(FetchNextInstructionTest, FetchRejectsPrefixesBeyondMaxInstructionSize) {
  // Builds n segment override prefixes followed by a NOP. Sized up front
  // rather than appended to, which keeps gcc from mis-analyzing the
  // reallocation and warning about the write.
  auto PrefixRun = [](size_t n) {
    vector<uint8_t> code(n + 1, Y_CPU_PREFIX_ES);
    code.back() = 0x90;  // NOP
    return code;
  };

  CPUTestHelper at_limit;
  at_limit.LoadCOM(PrefixRun(Y_CPU_MAX_PREFIX_BYTES));
  YCPUInstruction instruction;
  ASSERT_EQ(
      YCPUFetchNextInstruction(&at_limit.cpu_, &instruction),
      Y_CPU_FETCH_SUCCESS);
  EXPECT_EQ(instruction.opcode, 0x90);
  EXPECT_EQ(YCPUGetInstructionSegmentOverride(&instruction), Y_CPU_ES);
  EXPECT_EQ(instruction.size, Y_CPU_MAX_PREFIX_BYTES + 1);

  CPUTestHelper over_limit;
  over_limit.LoadCOM(PrefixRun(Y_CPU_MAX_PREFIX_BYTES + 1));
  ASSERT_EQ(
      YCPUFetchNextInstruction(&over_limit.cpu_, &instruction),
      Y_CPU_FETCH_PREFIX_TOO_LONG);
}

// A decode writes the fields it needs rather than zeroing the struct, so a
// destination reused across decodes must keep nothing of the instruction
// before it. Reuse is the ordinary case rather than an unusual one: YCPUTick()
// holds a single YCPUInstruction for the life of the CPU.
TEST_F(FetchNextInstructionTest, ADecodeKeepsNothingOfThePreviousInstruction) {
  CPUTestHelper helper;
  helper.LoadCOM({
      // ES: MOV AX, [BX+0x1234] - segment override, ModR/M and displacement.
      Y_CPU_PREFIX_ES,
      0x8B,
      0x87,
      0x34,
      0x12,
      // NOP - neither.
      0x90,
      // REP MOVSW - a repetition prefix and no ModR/M byte.
      Y_CPU_PREFIX_REP,
      0xA5,
      // MOV word [BX+SI+0x1234], 0x5678 - a ModR/M byte, a two byte
      // displacement and a two byte immediate.
      0xC7,
      0x80,
      0x34,
      0x12,
      0x78,
      0x56,
      // MOV AX, [BX] - ModR/M with zero displacement must clear the previous
      // displacement rather than keeping 0x1234.
      0x8B,
      0x07,
      // NOP - none of them.
      0x90,
  });

  // One destination for every decode, as YCPUTick() has.
  YCPUInstruction instruction = {0};
  auto Fetch = [&]() {
    ASSERT_EQ(
        YCPUFetchNextInstruction(&helper.cpu_, &instruction),
        Y_CPU_FETCH_SUCCESS);
    helper.cpu_.registers[Y_CPU_IP] += instruction.size;
  };

  Fetch();
  EXPECT_EQ(YCPUGetInstructionSegmentOverride(&instruction), Y_CPU_ES);
  EXPECT_EQ(instruction.displacement, 0x1234);

  Fetch();
  EXPECT_EQ(instruction.opcode, 0x90);
  EXPECT_EQ(
      YCPUGetInstructionSegmentOverride(&instruction),
      Y_CPU_NO_SEGMENT_OVERRIDE);
  EXPECT_EQ(YCPUGetInstructionRepetitionPrefix(&instruction), 0);

  Fetch();
  EXPECT_EQ(instruction.opcode, 0xA5);
  EXPECT_EQ(YCPUGetInstructionRepetitionPrefix(&instruction), Y_CPU_PREFIX_REP);

  Fetch();
  EXPECT_EQ(YCPUGetInstructionRepetitionPrefix(&instruction), 0);
  EXPECT_EQ(instruction.displacement, 0x1234);
  EXPECT_EQ(instruction.immediate, 0x5678);

  Fetch();
  EXPECT_EQ(instruction.opcode, 0x8B);
  EXPECT_EQ(instruction.displacement, 0);

  Fetch();
  EXPECT_EQ(instruction.opcode, 0x90);
  EXPECT_EQ(instruction.size, 1);
}

// Test fetching a sequence of instructions with 0, 1, and 2 displacement bytes,
// including a negative 8-bit displacement sign-extended at decode time.
TEST_F(FetchNextInstructionTest, FetchInstructionsWithDisplacement) {
  auto instructions = TestFetchInstructions(
      "fetch-displacement-test",
      // MOV r16, [r16+disp8] (positive)
      "mov ax, [bx+2]\n"
      // MOV r16, [r16+disp8] (negative: -2 = 0xFE -> 0xFFFE)
      "mov ax, [bx-2]\n"
      // MOV r16, [r16+disp16]
      "mov bx, [si+0x1234]\n"
      // MOV [r16+disp8], r8
      "mov [di+3], cl\n"
      // MOV [r16+disp16], r16
      "mov [bp+0x5678], dx\n"
      // MOV [r16], r16
      "mov ax, [bx]\n");

  ASSERT_EQ(instructions.size(), 6);
  // MOV r16, [r16+disp8] (positive)
  EXPECT_EQ(instructions[0].displacement, 0x0002);
  // MOV r16, [r16+disp8] (negative, sign-extended to 16 bits)
  EXPECT_EQ(instructions[1].displacement, 0xFFFE);
  // MOV r16, [r16+disp16]
  EXPECT_EQ(instructions[2].displacement, 0x1234);
  // MOV [r16+disp8], r8
  EXPECT_EQ(instructions[3].displacement, 0x0003);
  // MOV [r16+disp16], r16
  EXPECT_EQ(instructions[4].displacement, 0x5678);
  // MOV [r16], r16
  EXPECT_EQ(instructions[5].displacement, 0x0000);
}

// Negative 8-bit displacement executes against the sign-extended offset.
TEST_F(FetchNextInstructionTest, Negative8BitDisplacementExecutes) {
  auto helper =
      CPUTestHelper::CreateWithProgram("neg-disp8-exec", "mov ax, [bx-2]\n");
  helper->cpu_.registers[Y_CPU_DS] = 0;
  helper->cpu_.registers[Y_CPU_BX] = 0x0500;
  helper->memory_[0x04FE] = 0x34;
  helper->memory_[0x04FF] = 0x12;

  helper->ExecuteInstructions(1);
  EXPECT_EQ(helper->cpu_.registers[Y_CPU_AX], 0x1234);
}

// Instructions carrying both a 16-bit displacement and a 16-bit immediate (0xC7
// and 0x81) keep both fields distinct during decode and execution.
TEST_F(FetchNextInstructionTest, Both16BitDisplacementAnd16BitImmediate) {
  auto helper = CPUTestHelper::CreateWithProgram(
      "disp16-imm16",
      "mov word [bx+0x0200], 0x1234\n"
      "add word [bx+0x0200], 0x0111\n");
  helper->cpu_.registers[Y_CPU_DS] = 0;
  helper->cpu_.registers[Y_CPU_BX] = 0x0400;

  YCPUInstruction inst_mov;
  ASSERT_EQ(
      YCPUFetchNextInstruction(&helper->cpu_, &inst_mov), Y_CPU_FETCH_SUCCESS);
  EXPECT_EQ(inst_mov.opcode, 0xC7);
  EXPECT_EQ(inst_mov.displacement, 0x0200);
  EXPECT_EQ(inst_mov.immediate, 0x1234);

  helper->ExecuteInstructions(2);
  EXPECT_EQ(helper->memory_[0x0600], 0x45);
  EXPECT_EQ(helper->memory_[0x0601], 0x13);
}

// Test 0xF6 and 0xF7 instructions with immediate data.
TEST_F(FetchNextInstructionTest, FetchF6F7Instructions) {
  auto instructions = TestFetchInstructions(
      "fetch-f6f7-test",
      // NOT r/m8
      "not bl\n"
      // MUL r/m16
      "mul cx\n"
      // TEST r/m8, imm8
      "test byte [bx], 0x01\n"
      // TEST r/m16, imm16
      "test word [si+0x1234], 0x0002\n");

  ASSERT_EQ(instructions.size(), 4);

  // NOT r/m8
  EXPECT_EQ(instructions[0].opcode, 0xf6);
  EXPECT_EQ(instructions[0].size, 2);
  // MUL r/m16
  EXPECT_EQ(instructions[1].opcode, 0xf7);
  EXPECT_EQ(instructions[1].size, 2);
  // TEST r/m8, imm8
  EXPECT_EQ(instructions[2].opcode, 0xf6);
  EXPECT_EQ(instructions[2].size, 3);
  EXPECT_EQ(instructions[2].immediate, 0x0001);
  // TEST r/m16, imm16
  EXPECT_EQ(instructions[3].opcode, 0xf7);
  EXPECT_EQ(instructions[3].size, 6);
  EXPECT_EQ(instructions[3].displacement, 0x1234);
  EXPECT_EQ(instructions[3].immediate, 0x0002);
}

// Test fetching JMP and CALL instructions with different immediate sizes.
// Direct far JMP (0xEA) and CALL (0x9A) store their 16-bit target offset in
// immediate and their 16-bit target segment in displacement.
TEST_F(FetchNextInstructionTest, FetchJmpCallInstructions) {
  auto instructions = TestFetchInstructions(
      "fetch-jmp-call-test",
      // JMP rel16
      "jmp 0x1234\n"
      // CALL rel16
      "call 0x5678\n"
      // JMP ptr16:16
      "jmp 0x9abc:0xdef0\n"
      // CALL ptr16:16
      "call 0x1357:0x2468\n");

  ASSERT_EQ(instructions.size(), 4);

  // JMP rel16
  EXPECT_EQ(instructions[0].opcode, 0xe9);
  EXPECT_EQ(instructions[0].size, 3);
  EXPECT_EQ(instructions[0].immediate, 0x1131);

  // CALL rel16
  EXPECT_EQ(instructions[1].opcode, 0xe8);
  EXPECT_EQ(instructions[1].size, 3);
  EXPECT_EQ(instructions[1].immediate, 0x5572);

  // JMP ptr16:16
  EXPECT_EQ(instructions[2].opcode, 0xea);
  EXPECT_EQ(instructions[2].size, 5);
  EXPECT_EQ(instructions[2].immediate, 0xdef0);
  EXPECT_EQ(instructions[2].displacement, 0x9abc);

  // CALL ptr16:16
  EXPECT_EQ(instructions[3].opcode, 0x9a);
  EXPECT_EQ(instructions[3].size, 5);
  EXPECT_EQ(instructions[3].immediate, 0x2468);
  EXPECT_EQ(instructions[3].displacement, 0x1357);
}

// Direct far JMP and CALL execute using the segment stored in displacement and
// the offset stored in immediate.
TEST_F(FetchNextInstructionTest, DirectFarCallAndJumpExecute) {
  auto jmp_helper = CPUTestHelper::CreateWithProgram(
      "direct-far-jmp-exec", "jmp 0x1234:0x5678\n");
  jmp_helper->ExecuteInstructions(1);
  EXPECT_EQ(jmp_helper->cpu_.registers[Y_CPU_CS], 0x1234);
  EXPECT_EQ(jmp_helper->cpu_.registers[Y_CPU_IP], 0x5678);

  auto call_helper = CPUTestHelper::CreateWithProgram(
      "direct-far-call-exec", "call 0x2345:0x6789\n");
  call_helper->cpu_.registers[Y_CPU_SS] = 0;
  call_helper->cpu_.registers[Y_CPU_SP] = 0x0800;
  call_helper->ExecuteInstructions(1);
  EXPECT_EQ(call_helper->cpu_.registers[Y_CPU_CS], 0x2345);
  EXPECT_EQ(call_helper->cpu_.registers[Y_CPU_IP], 0x6789);
  EXPECT_EQ(call_helper->cpu_.registers[Y_CPU_SP], 0x07FC);
  // Pushed return IP = 0x0105, CS = 0x0000.
  EXPECT_EQ(call_helper->memory_[0x07FC], 0x05);
  EXPECT_EQ(call_helper->memory_[0x07FD], 0x01);
  EXPECT_EQ(call_helper->memory_[0x07FE], 0x00);
  EXPECT_EQ(call_helper->memory_[0x07FF], 0x00);
}