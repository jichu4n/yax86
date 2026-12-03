#ifndef YAX86_IMPLEMENTATION
#include "../util/common.h"
#include "instructions.h"
#include "operands.h"
#include "types.h"
#endif  // YAX86_IMPLEMENTATION

enum {
  // Bit positions within the FLAGS register, derived from YCPUFlag so they
  // cannot drift from cpu/public.h. Multiplying (x >> 31) by Y_CPU_SF or
  // Y_CPU_OF instead causes GCC on Cortex-M0+ to lower to asrs/movs/lsls/ands
  // rather than lsrs/lsls (+212 bytes of core .text, 0.24% slower).
  Y_CPU_CF_BIT = (Y_CPU_CF & 0xAAAA ? 1 : 0) | (Y_CPU_CF & 0xCCCC ? 2 : 0) |
      (Y_CPU_CF & 0xF0F0 ? 4 : 0) | (Y_CPU_CF & 0xFF00 ? 8 : 0),
  Y_CPU_ZF_BIT = (Y_CPU_ZF & 0xAAAA ? 1 : 0) | (Y_CPU_ZF & 0xCCCC ? 2 : 0) |
      (Y_CPU_ZF & 0xF0F0 ? 4 : 0) | (Y_CPU_ZF & 0xFF00 ? 8 : 0),
  Y_CPU_SF_BIT = (Y_CPU_SF & 0xAAAA ? 1 : 0) | (Y_CPU_SF & 0xCCCC ? 2 : 0) |
      (Y_CPU_SF & 0xF0F0 ? 4 : 0) | (Y_CPU_SF & 0xFF00 ? 8 : 0),
  Y_CPU_OF_BIT = (Y_CPU_OF & 0xAAAA ? 1 : 0) | (Y_CPU_OF & 0xCCCC ? 2 : 0) |
      (Y_CPU_OF & 0xF0F0 ? 4 : 0) | (Y_CPU_OF & 0xFF00 ? 8 : 0),

  // Masks of flags updated together by each instruction group.
  Y_CPU_COMMON_FLAGS_MASK = Y_CPU_PF | Y_CPU_ZF | Y_CPU_SF,
  Y_CPU_BOOLEAN_FLAGS_MASK = Y_CPU_COMMON_FLAGS_MASK | Y_CPU_CF | Y_CPU_OF,
  Y_CPU_INC_DEC_FLAGS_MASK = Y_CPU_COMMON_FLAGS_MASK | Y_CPU_AF | Y_CPU_OF,
  Y_CPU_ARITHMETIC_FLAGS_MASK = Y_CPU_INC_DEC_FLAGS_MASK | Y_CPU_CF,
  Y_CPU_SHIFT_FLAGS_MASK = Y_CPU_COMMON_FLAGS_MASK | Y_CPU_CF | Y_CPU_OF,
  Y_CPU_ROTATE_FLAGS_MASK = Y_CPU_CF | Y_CPU_OF,
};

// Precomputed parity flag bit (Y_CPU_PF when the byte has an even number of
// set bits, 0 otherwise), indexed by the low byte of a result.
Y_FILE_PRIVATE const uint8_t YCPUParityFlag[256] = {
    Y_CPU_PF, 0,        0,        Y_CPU_PF, 0,        Y_CPU_PF, Y_CPU_PF,
    0,        0,        Y_CPU_PF, Y_CPU_PF, 0,        Y_CPU_PF, 0,
    0,        Y_CPU_PF, 0,        Y_CPU_PF, Y_CPU_PF, 0,        Y_CPU_PF,
    0,        0,        Y_CPU_PF, Y_CPU_PF, 0,        0,        Y_CPU_PF,
    0,        Y_CPU_PF, Y_CPU_PF, 0,        0,        Y_CPU_PF, Y_CPU_PF,
    0,        Y_CPU_PF, 0,        0,        Y_CPU_PF, Y_CPU_PF, 0,
    0,        Y_CPU_PF, 0,        Y_CPU_PF, Y_CPU_PF, 0,        Y_CPU_PF,
    0,        0,        Y_CPU_PF, 0,        Y_CPU_PF, Y_CPU_PF, 0,
    0,        Y_CPU_PF, Y_CPU_PF, 0,        Y_CPU_PF, 0,        0,
    Y_CPU_PF, 0,        Y_CPU_PF, Y_CPU_PF, 0,        Y_CPU_PF, 0,
    0,        Y_CPU_PF, Y_CPU_PF, 0,        0,        Y_CPU_PF, 0,
    Y_CPU_PF, Y_CPU_PF, 0,        Y_CPU_PF, 0,        0,        Y_CPU_PF,
    0,        Y_CPU_PF, Y_CPU_PF, 0,        0,        Y_CPU_PF, Y_CPU_PF,
    0,        Y_CPU_PF, 0,        0,        Y_CPU_PF, Y_CPU_PF, 0,
    0,        Y_CPU_PF, 0,        Y_CPU_PF, Y_CPU_PF, 0,        0,
    Y_CPU_PF, Y_CPU_PF, 0,        Y_CPU_PF, 0,        0,        Y_CPU_PF,
    0,        Y_CPU_PF, Y_CPU_PF, 0,        Y_CPU_PF, 0,        0,
    Y_CPU_PF, Y_CPU_PF, 0,        0,        Y_CPU_PF, 0,        Y_CPU_PF,
    Y_CPU_PF, 0,        0,        Y_CPU_PF, Y_CPU_PF, 0,        Y_CPU_PF,
    0,        0,        Y_CPU_PF, Y_CPU_PF, 0,        0,        Y_CPU_PF,
    0,        Y_CPU_PF, Y_CPU_PF, 0,        Y_CPU_PF, 0,        0,
    Y_CPU_PF, 0,        Y_CPU_PF, Y_CPU_PF, 0,        0,        Y_CPU_PF,
    Y_CPU_PF, 0,        Y_CPU_PF, 0,        0,        Y_CPU_PF, Y_CPU_PF,
    0,        0,        Y_CPU_PF, 0,        Y_CPU_PF, Y_CPU_PF, 0,
    0,        Y_CPU_PF, Y_CPU_PF, 0,        Y_CPU_PF, 0,        0,
    Y_CPU_PF, 0,        Y_CPU_PF, Y_CPU_PF, 0,        Y_CPU_PF, 0,
    0,        Y_CPU_PF, Y_CPU_PF, 0,        0,        Y_CPU_PF, 0,
    Y_CPU_PF, Y_CPU_PF, 0,        Y_CPU_PF, 0,        0,        Y_CPU_PF,
    0,        Y_CPU_PF, Y_CPU_PF, 0,        0,        Y_CPU_PF, Y_CPU_PF,
    0,        Y_CPU_PF, 0,        0,        Y_CPU_PF, 0,        Y_CPU_PF,
    Y_CPU_PF, 0,        Y_CPU_PF, 0,        0,        Y_CPU_PF, Y_CPU_PF,
    0,        0,        Y_CPU_PF, 0,        Y_CPU_PF, Y_CPU_PF, 0,
    0,        Y_CPU_PF, Y_CPU_PF, 0,        Y_CPU_PF, 0,        0,
    Y_CPU_PF, Y_CPU_PF, 0,        0,        Y_CPU_PF, 0,        Y_CPU_PF,
    Y_CPU_PF, 0,        Y_CPU_PF, 0,        0,        Y_CPU_PF, 0,
    Y_CPU_PF, Y_CPU_PF, 0,        0,        Y_CPU_PF, Y_CPU_PF, 0,
    Y_CPU_PF, 0,        0,        Y_CPU_PF,
};

// Left shift that moves the sign bit of a value of the given width to bit 31
// (24 for Y_CPU_BYTE, 16 for Y_CPU_WORD), clearing any bits above the width.
Y_FILE_PRIVATE uint32_t YCPUShiftToSignBit(YCPUWidth width) {
  return (3u - (uint32_t)width) << 3;
}

// Compute ZF, SF and PF in their FLAGS register positions.
Y_FILE_PRIVATE uint16_t
YCPUComputeCommonFlags(uint32_t result, uint32_t shift_to_top) {
  const uint32_t top = result << shift_to_top;
  return (uint16_t)(((uint32_t)(top == 0) << Y_CPU_ZF_BIT) |
                    ((top >> 31) << Y_CPU_SF_BIT) |
                    YCPUParityFlag[result & 0xFFu]);
}

Y_MODULE_PRIVATE void YCPUSetCommonFlags(
    YCPUState* cpu, YCPUWidth width, uint32_t result) {
  const uint16_t bits =
      YCPUComputeCommonFlags(result, YCPUShiftToSignBit(width));
  cpu->flags = (uint16_t)((cpu->flags & ~Y_CPU_COMMON_FLAGS_MASK) | bits);
}

// Boolean instructions (AND, OR, XOR, TEST) combine YCPUOperandValues whose
// high bytes are already zero for Y_CPU_BYTE, so result == 0 needs no width
// mask.
Y_MODULE_PRIVATE void YCPUSetFlagsAfterBoolean(
    YCPUState* cpu, YCPUWidth width, uint32_t result) {
  const uint16_t bits =
      (uint16_t)(((uint32_t)(result == 0) << Y_CPU_ZF_BIT) |
                 ((result >> ((uint32_t)width << 3)) & Y_CPU_SF) |
                 YCPUParityFlag[result & 0xFFu]);
  cpu->flags = (uint16_t)((cpu->flags & ~Y_CPU_BOOLEAN_FLAGS_MASK) | bits);
}

// Addition flags for result = op1 + op2 + carry with op1 and op2 zero-extended
// to width: bit 4 of (op1 ^ op2 ^ result) is the carry into bit 4 (AF),
// (~(op1 ^ op2) & (op1 ^ result)) holds signed overflow at the sign bit (OF),
// and bit 8 (byte) or 16 (word) of result is the carry out (CF).
Y_MODULE_PRIVATE void YCPUSetFlagsAfterAdd(
    YCPUState* cpu, YCPUWidth width, uint32_t op1, uint32_t op2,
    uint32_t result) {
  const uint32_t shift_to_top = YCPUShiftToSignBit(width);
  const uint32_t xor_ops = op1 ^ op2;
  const uint32_t of_raw = ~xor_ops & (op1 ^ result);
  const uint16_t bits =
      (uint16_t)(YCPUComputeCommonFlags(result, shift_to_top) |
                 ((xor_ops ^ result) & Y_CPU_AF) |
                 (((of_raw << shift_to_top) >> 31) << Y_CPU_OF_BIT) |
                 ((((result >> 1) << shift_to_top) >> 31) << Y_CPU_CF_BIT));
  cpu->flags = (uint16_t)((cpu->flags & ~Y_CPU_ARITHMETIC_FLAGS_MASK) | bits);
}

// Increment flags for result = op1 + 1 (preserves CF). Bit 4 of 1 is 0 so AF
// is bit 4 of (op1 ^ result), and signed overflow occurs only when the sign bit
// flips from 0 to 1 (~op1 & result).
Y_MODULE_PRIVATE void YCPUSetFlagsAfterInc(
    YCPUState* cpu, YCPUWidth width, uint32_t op1, uint32_t result) {
  const uint32_t shift_to_top = YCPUShiftToSignBit(width);
  const uint32_t of_raw = ~op1 & result;
  const uint16_t bits =
      (uint16_t)(YCPUComputeCommonFlags(result, shift_to_top) |
                 ((op1 ^ result) & Y_CPU_AF) |
                 (((of_raw << shift_to_top) >> 31) << Y_CPU_OF_BIT));
  cpu->flags = (uint16_t)((cpu->flags & ~Y_CPU_INC_DEC_FLAGS_MASK) | bits);
}

// Subtraction flags for result = op1 - op2 - borrow with op1 and op2
// zero-extended to width: bit 4 of (op1 ^ op2 ^ result) is the borrow from bit
// 4 (AF), ((op1 ^ op2) & (op1 ^ result)) holds signed overflow at the sign bit
// (OF, independent of borrow), and uint32_t underflow sets bit 31 (CF).
Y_MODULE_PRIVATE void YCPUSetFlagsAfterSub(
    YCPUState* cpu, YCPUWidth width, uint32_t op1, uint32_t op2,
    uint32_t result) {
  const uint32_t shift_to_top = YCPUShiftToSignBit(width);
  const uint32_t xor_ops = op1 ^ op2;
  const uint32_t of_raw = xor_ops & (op1 ^ result);
  const uint16_t bits =
      (uint16_t)(YCPUComputeCommonFlags(result, shift_to_top) |
                 ((xor_ops ^ result) & Y_CPU_AF) |
                 (((of_raw << shift_to_top) >> 31) << Y_CPU_OF_BIT) |
                 ((result >> 31) << Y_CPU_CF_BIT));
  cpu->flags = (uint16_t)((cpu->flags & ~Y_CPU_ARITHMETIC_FLAGS_MASK) | bits);
}

// Decrement flags for result = op1 - 1 (preserves CF). Bit 4 of 1 is 0 so AF
// is bit 4 of (op1 ^ result), and signed overflow occurs only when the sign bit
// flips from 1 to 0 (op1 & ~result).
Y_MODULE_PRIVATE void YCPUSetFlagsAfterDec(
    YCPUState* cpu, YCPUWidth width, uint32_t op1, uint32_t result) {
  const uint32_t shift_to_top = YCPUShiftToSignBit(width);
  const uint32_t of_raw = op1 & ~result;
  const uint16_t bits =
      (uint16_t)(YCPUComputeCommonFlags(result, shift_to_top) |
                 ((op1 ^ result) & Y_CPU_AF) |
                 (((of_raw << shift_to_top) >> 31) << Y_CPU_OF_BIT));
  cpu->flags = (uint16_t)((cpu->flags & ~Y_CPU_INC_DEC_FLAGS_MASK) | bits);
}

Y_MODULE_PRIVATE void YCPUSetFlagsAfterShift(
    YCPUState* cpu, YCPUWidth width, uint32_t result, bool carry,
    bool overflow) {
  const uint16_t bits =
      (uint16_t)(YCPUComputeCommonFlags(result, YCPUShiftToSignBit(width)) |
                 ((uint16_t)carry << Y_CPU_CF_BIT) |
                 ((uint16_t)overflow << Y_CPU_OF_BIT));
  cpu->flags = (uint16_t)((cpu->flags & ~Y_CPU_SHIFT_FLAGS_MASK) | bits);
}

Y_MODULE_PRIVATE void YCPUSetCarryAndOverflowFlags(
    YCPUState* cpu, bool carry, bool overflow) {
  const uint16_t bits = (uint16_t)(((uint16_t)carry << Y_CPU_CF_BIT) |
                                   ((uint16_t)overflow << Y_CPU_OF_BIT));
  cpu->flags = (uint16_t)((cpu->flags & ~Y_CPU_ROTATE_FLAGS_MASK) | bits);
}

Y_MODULE_PRIVATE void YCPUSetArithmeticFlags(YCPUState* cpu, uint16_t flags) {
  cpu->flags = (uint16_t)((cpu->flags & ~Y_CPU_ARITHMETIC_FLAGS_MASK) | flags);
}

Y_MODULE_PRIVATE uint16_t YCPUToFlagsRegisterValue(uint16_t value) {
  return (value | (uint16_t)Y_CPU_FLAGS_ALWAYS_SET) &
         ~(uint16_t)Y_CPU_FLAGS_ALWAYS_CLEAR;
}

// Write a word where the stack pointer already points. The caller is
// responsible for having made room for it.
Y_MODULE_PRIVATE void YCPUWriteToStackTop(
    YCPUState* cpu, YCPUOperandValue value) {
  YCPUOperandAddress address = {
      .type = Y_CPU_OPERAND_ADDRESS_TYPE_MEMORY,
      .register_index = Y_CPU_SS,
      .offset = cpu->registers[Y_CPU_SP],
  };
  YCPUWriteMemoryOperandWord(cpu, &address, value);
}

Y_MODULE_PRIVATE void YCPUPushValue(YCPUState* cpu, YCPUOperandValue value) {
  cpu->registers[Y_CPU_SP] -= 2;
  YCPUWriteToStackTop(cpu, value);
}

Y_MODULE_PRIVATE void YCPUPushSourceOperand(
    YCPUState* cpu, const YCPUOperand* src) {
  cpu->registers[Y_CPU_SP] -= 2;
  // The 8086/8088 moves the stack pointer before it reads the source, so
  // PUSH SP stores the value SP has after the decrement rather than the one it
  // had on entry. SP is the only source that can tell the difference. The
  // 80286 and later store the entry value instead.
  const bool is_source_stack_pointer =
      src->address.type == Y_CPU_OPERAND_ADDRESS_TYPE_REGISTER &&
      src->address.register_index == Y_CPU_SP;
  const YCPUOperandValue value =
      is_source_stack_pointer ? cpu->registers[Y_CPU_SP] : src->value;
  YCPUWriteToStackTop(cpu, value);
}

Y_MODULE_PRIVATE YCPUOperandValue YCPUPop(YCPUState* cpu) {
  YCPUOperandAddress address = {
      .type = Y_CPU_OPERAND_ADDRESS_TYPE_MEMORY,
      .register_index = Y_CPU_SS,
      .offset = cpu->registers[Y_CPU_SP],
  };
  YCPUOperandValue value = YCPUReadMemoryOperandWord(cpu, &address);
  cpu->registers[Y_CPU_SP] += 2;
  return value;
}

// Dummy instruction for unsupported opcodes.
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteNoOp(Y_UNUSED const YCPUInstructionContext* ctx) {
  return Y_CPU_INSTRUCTION_EXECUTED;
}

// Handler for the eight opcode bytes that are prefixes rather than
// instructions. The prefix decoder consumes those bytes before an opcode is
// looked up, so a decoded instruction never names one and this is unreachable
// from YCPUTick(). It exists so that every entry in the opcode table is
// callable, which is what lets the tick path dispatch without first checking
// for a null handler.
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteInvalidOpcode(Y_UNUSED const YCPUInstructionContext* ctx) {
  return Y_CPU_INSTRUCTION_INVALID;
}
