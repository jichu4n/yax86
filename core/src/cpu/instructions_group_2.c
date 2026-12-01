#ifndef YAX86_IMPLEMENTATION
#include "../util/common.h"
#include "cycles.h"
#include "instructions.h"
#include "operands.h"
#include "types.h"
#endif  // YAX86_IMPLEMENTATION

// ============================================================================
// Group 2 - ROL, ROR, RCL, RCR, SHL, SHR, SAL, SAR
// ============================================================================

typedef YCPUInstructionResult (*YCPUGroup2ExecuteInstructionFn)(
    const YCPUInstructionContext* ctx, YCPUOperand* op, uint8_t count);

// The 8086/8088 shifts one bit at a time and recomputes the overflow flag on
// every pass, so a multi-bit shift leaves behind the flag from its last pass
// rather than an undefined value. Each rule below is that last pass written in
// closed form.

enum {
  // Sign bit of a byte (and of a word once shifted right by 8).
  Y_CPU_BYTE_SIGN_BIT = 0x80,
};

// Whether the sign bit of value at width (bit 7 for byte, bit 15 for word) is
// set.
Y_FILE_PRIVATE bool YCPUIsSignBitSet(YCPUWidth width, uint32_t value) {
  return ((value >> ((uint32_t)width << 3)) & Y_CPU_BYTE_SIGN_BIT) != 0;
}

// Overflow after a left shift or rotate: the bit shifted out of the top
// differs from the sign bit left behind, which is to say the last pass changed
// the sign of the value.
Y_FILE_PRIVATE bool YCPUOverflowAfterLeftShift(
    YCPUWidth width, uint32_t result, bool did_carry) {
  return did_carry != YCPUIsSignBitSet(width, result);
}

// Overflow after a right rotate: the top two bits of the result differ. The
// bit rotated into the top came from the bottom, so this again says the last
// pass changed the sign of the value.
Y_FILE_PRIVATE bool YCPUOverflowAfterRightRotate(
    YCPUWidth width, uint32_t result) {
  const uint32_t top = result >> ((uint32_t)width << 3);
  return ((top ^ (top << 1)) & Y_CPU_BYTE_SIGN_BIT) != 0;
}

// The 8086/8088 does not mask the shift count the way the 80186 and later do,
// so a count taken from CL can be as large as 255. Once an operand has been
// shifted past its own width there is nothing left in it and nothing left to
// fall out of it, so every larger count behaves alike. Clamping to just past
// the width keeps that true while holding the shifts below the width of the
// intermediate they are computed in, where C leaves them undefined.
Y_FILE_PRIVATE uint8_t
YCPUClampShiftCount(const YCPUInstructionContext* ctx, uint8_t count) {
  const uint8_t limit = YCPUNumBits[ctx->metadata->width] + 1;
  return count > limit ? limit : count;
}

// SHL r/m8, 1
// SHL r/m16, 1
// SHL r/m8, CL
// SHL r/m16, CL
Y_FILE_PRIVATE YCPUInstructionResult YCPUExecuteGroup2Shl(
    const YCPUInstructionContext* ctx, YCPUOperand* op, uint8_t count) {
  // Return early if count is 0, so as to not affect flags.
  if (count == 0) {
    return Y_CPU_INSTRUCTION_EXECUTED;
  }
  const YCPUWidth width = ctx->metadata->width;
  count = YCPUClampShiftCount(ctx, count);
  uint32_t value = YCPUFromOperand(op);
  uint32_t result = (value << count) & YCPUMaxValue[width];
  YCPUWriteOperand(ctx, op, result);
  const bool last_msb = YCPUIsSignBitSet(width, value << (count - 1));
  YCPUSetFlagsAfterShift(
      ctx->cpu, width, result, last_msb,
      YCPUOverflowAfterLeftShift(width, result, last_msb));
  return Y_CPU_INSTRUCTION_EXECUTED;
}

// SHR r/m8, 1
// SHR r/m16, 1
// SHR r/m8, CL
// SHR r/m16, CL
Y_FILE_PRIVATE Y_HOT YCPUInstructionResult YCPUExecuteGroup2Shr(
    const YCPUInstructionContext* ctx, YCPUOperand* op, uint8_t count) {
  // Return early if count is 0, so as to not affect flags.
  if (count == 0) {
    return Y_CPU_INSTRUCTION_EXECUTED;
  }
  const YCPUWidth width = ctx->metadata->width;
  count = YCPUClampShiftCount(ctx, count);
  uint32_t value = YCPUFromOperand(op);
  uint32_t result = value >> count;
  YCPUWriteOperand(ctx, op, result);
  const bool last_lsb = ((value >> (count - 1)) & 1u) != 0;
  // A right shift clears the sign bit on its first pass, so only a shift by
  // one can leave a sign change behind.
  const bool original_msb = YCPUIsSignBitSet(width, value);
  YCPUSetFlagsAfterShift(
      ctx->cpu, width, result, last_lsb, (count == 1) & original_msb);
  return Y_CPU_INSTRUCTION_EXECUTED;
}

// SAR r/m8, 1
// SAR r/m16, 1
// SAR r/m8, CL
// SAR r/m16, CL
Y_FILE_PRIVATE YCPUInstructionResult YCPUExecuteGroup2Sar(
    const YCPUInstructionContext* ctx, YCPUOperand* op, uint8_t count) {
  // Return early if count is 0, so as to not affect flags.
  if (count == 0) {
    return Y_CPU_INSTRUCTION_EXECUTED;
  }
  const YCPUWidth width = ctx->metadata->width;
  count = YCPUClampShiftCount(ctx, count);
  int32_t value = YCPUFromSignedOperand(width, op);
  int32_t result = value >> count;
  YCPUWriteOperand(ctx, op, (uint32_t)result);
  const bool last_lsb = ((value >> (count - 1)) & 1) != 0;
  // An arithmetic right shift preserves the sign bit, so it can never
  // overflow.
  YCPUSetFlagsAfterShift(ctx->cpu, width, (uint32_t)result, last_lsb, false);
  return Y_CPU_INSTRUCTION_EXECUTED;
}

// ROL r/m8, 1
// ROL r/m16, 1
// ROL r/m8, CL
// ROL r/m16, CL
Y_FILE_PRIVATE YCPUInstructionResult YCPUExecuteGroup2Rol(
    const YCPUInstructionContext* ctx, YCPUOperand* op, uint8_t count) {
  // Return early if count is 0, so as to not affect flags.
  if (count == 0) {
    return Y_CPU_INSTRUCTION_EXECUTED;
  }
  const YCPUWidth width = ctx->metadata->width;
  // The 8086 computes the modulus of the count after the zero check, which is
  // different than the 80286 and later processors.
  uint8_t effective_count = count % YCPUNumBits[width];
  uint32_t value = YCPUFromOperand(op);
  uint32_t result = (value << effective_count) |
                    (value >> (YCPUNumBits[width] - effective_count));
  YCPUWriteOperand(ctx, op, result);
  const bool last_msb = (result & 1u) != 0;
  YCPUSetCarryAndOverflowFlags(
      ctx->cpu, last_msb, YCPUOverflowAfterLeftShift(width, result, last_msb));
  return Y_CPU_INSTRUCTION_EXECUTED;
}

// ROR r/m8, 1
// ROR r/m16, 1
// ROR r/m8, CL
// ROR r/m16, CL
Y_FILE_PRIVATE YCPUInstructionResult YCPUExecuteGroup2Ror(
    const YCPUInstructionContext* ctx, YCPUOperand* op, uint8_t count) {
  // Return early if count is 0, so as to not affect flags.
  if (count == 0) {
    return Y_CPU_INSTRUCTION_EXECUTED;
  }
  const YCPUWidth width = ctx->metadata->width;
  // The 8086 computes the modulus of the count after the zero check, which is
  // different than the 80286 and later processors.
  uint8_t effective_count = count % YCPUNumBits[width];
  uint32_t value = YCPUFromOperand(op);
  uint32_t result = (value >> effective_count) |
                    (value << (YCPUNumBits[width] - effective_count));
  YCPUWriteOperand(ctx, op, result);
  const bool last_lsb = YCPUIsSignBitSet(width, result);
  YCPUSetCarryAndOverflowFlags(
      ctx->cpu, last_lsb, YCPUOverflowAfterRightRotate(width, result));
  return Y_CPU_INSTRUCTION_EXECUTED;
}

// RCL r/m8, 1
// RCL r/m16, 1
// RCL r/m8, CL
// RCL r/m16, CL
Y_FILE_PRIVATE YCPUInstructionResult YCPUExecuteGroup2Rcl(
    const YCPUInstructionContext* ctx, YCPUOperand* op, uint8_t count) {
  // Return early if count is 0, so as to not affect flags.
  if (count == 0) {
    return Y_CPU_INSTRUCTION_EXECUTED;
  }
  const YCPUWidth width = ctx->metadata->width;
  // Rotating through the carry flag cycles over one more bit than the operand
  // is wide. A whole number of cycles puts the value and the carry back the
  // way they were, but the passes still happened, so the overflow flag is
  // still left over from the last one.
  uint8_t effective_count = count % (YCPUNumBits[width] + 1);
  uint32_t value = YCPUFromOperand(op);
  uint32_t result = value;
  bool last_msb = YCPUGetFlag(ctx->cpu, Y_CPU_CF);
  if (effective_count > 0) {
    uint32_t cf_value = last_msb ? (1u << (effective_count - 1)) : 0;
    result = ((value << effective_count) | cf_value |
              (value >> (YCPUNumBits[width] - (effective_count - 1)))) &
             YCPUMaxValue[width];
    YCPUWriteOperand(ctx, op, result);
    last_msb = YCPUIsSignBitSet(width, value << (effective_count - 1));
  }
  YCPUSetCarryAndOverflowFlags(
      ctx->cpu, last_msb, YCPUOverflowAfterLeftShift(width, result, last_msb));
  return Y_CPU_INSTRUCTION_EXECUTED;
}

// RCR r/m8, 1
// RCR r/m16, 1
// RCR r/m8, CL
// RCR r/m16, CL
Y_FILE_PRIVATE YCPUInstructionResult YCPUExecuteGroup2Rcr(
    const YCPUInstructionContext* ctx, YCPUOperand* op, uint8_t count) {
  // Return early if count is 0, so as to not affect flags.
  if (count == 0) {
    return Y_CPU_INSTRUCTION_EXECUTED;
  }
  const YCPUWidth width = ctx->metadata->width;
  // As with RCL, a whole number of cycles restores the value and the carry but
  // still leaves the overflow flag from the last pass.
  uint8_t effective_count = count % (YCPUNumBits[width] + 1);
  uint32_t value = YCPUFromOperand(op);
  uint32_t result = value;
  bool last_lsb = YCPUGetFlag(ctx->cpu, Y_CPU_CF);
  if (effective_count > 0) {
    uint32_t cf_value =
        last_lsb ? (YCPUSignBit[width] >> (effective_count - 1)) : 0;
    result = ((value >> effective_count) | cf_value |
              (value << (YCPUNumBits[width] - (effective_count - 1)))) &
             YCPUMaxValue[width];
    YCPUWriteOperand(ctx, op, result);
    last_lsb = ((value >> (effective_count - 1)) & 1u) != 0;
  }
  YCPUSetCarryAndOverflowFlags(
      ctx->cpu, last_lsb, YCPUOverflowAfterRightRotate(width, result));
  return Y_CPU_INSTRUCTION_EXECUTED;
}

// SETMO r/m8, 1
// SETMO r/m16, 1
// SETMOC r/m8, CL
// SETMOC r/m16, CL
//
// Undocumented. REG 6 of the shift group is a distinct operation on the
// 8086/8088 rather than an alias of SAL: it sets every bit of the operand,
// hence "set minus one". The count still gates it, so the CL forms - SETMOC,
// "set minus one conditional" - do nothing at all when CL is zero.
//
// Nothing an IBM PC/XT runs uses this, but leaving REG 6 aliased to SAL would
// silently give a different answer than the hardware for the same encoding,
// and the operation is a single store.
Y_FILE_PRIVATE YCPUInstructionResult YCPUExecuteGroup2Setmo(
    const YCPUInstructionContext* ctx, YCPUOperand* op, uint8_t count) {
  // Return early if count is 0, so as to not affect flags.
  if (count == 0) {
    return Y_CPU_INSTRUCTION_EXECUTED;
  }
  const uint32_t result = YCPUMaxValue[ctx->metadata->width];
  YCPUWriteOperand(ctx, op, result);
  // Every bit of result (0xFF or 0xFFFF) is 1: non-zero, sign bit set, low byte
  // has even parity; CF, AF and OF are cleared.
  YCPUSetArithmeticFlags(ctx->cpu, Y_CPU_SF | Y_CPU_PF);
  return Y_CPU_INSTRUCTION_EXECUTED;
}

Y_FILE_PRIVATE const YCPUGroup2ExecuteInstructionFn
    YCPUGroup2ExecuteInstructionFns[] = {
        YCPUExecuteGroup2Rol,    // 0 - ROL
        YCPUExecuteGroup2Ror,    // 1 - ROR
        YCPUExecuteGroup2Rcl,    // 2 - RCL
        YCPUExecuteGroup2Rcr,    // 3 - RCR
        YCPUExecuteGroup2Shl,    // 4 - SHL
        YCPUExecuteGroup2Shr,    // 5 - SHR
        YCPUExecuteGroup2Setmo,  // 6 - SETMO / SETMOC
        YCPUExecuteGroup2Sar,    // 7 - SAR
};

// Group 2 shift / rotate by 1.
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteGroup2ShiftOrRotateBy1Instruction(
    const YCPUInstructionContext* ctx) {
  const YCPUGroup2ExecuteInstructionFn fn =
      YCPUGroup2ExecuteInstructionFns[ctx->instruction->mod_rm.reg];
  YCPUOperand op;
  YCPUReadRegisterOrMemoryOperand(ctx, &op);
  return fn(ctx, &op, 1);
}

// Group 2 shift / rotate by CL.
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteGroup2ShiftOrRotateByCLInstruction(
    const YCPUInstructionContext* ctx) {
  const YCPUGroup2ExecuteInstructionFn fn =
      YCPUGroup2ExecuteInstructionFns[ctx->instruction->mod_rm.reg];
  YCPUOperand op;
  YCPUReadRegisterOrMemoryOperand(ctx, &op);
  const uint8_t count = ctx->cpu->registers[Y_CPU_CX] & 0xFF;
  // A shift by CL works through the count a bit at a time.
  YCPUAddCycles(ctx->cpu, (uint16_t)count * Y_CPU_SHIFT_CYCLES_PER_BIT);
  return fn(ctx, &op, count);
}
