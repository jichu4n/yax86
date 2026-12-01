#ifndef YAX86_IMPLEMENTATION
#include "../util/common.h"
#include "instructions.h"
#include "operands.h"
#include "types.h"
#endif  // YAX86_IMPLEMENTATION

// ============================================================================
// SUB, SBB, and DEC instructions
// ============================================================================

// Common logic for SUB instructions
Y_MODULE_PRIVATE YCPUInstructionResult YCPUExecuteSub(
    const YCPUInstructionContext* ctx, YCPUOperand* dest,
    YCPUOperandValue src_value) {
  const uint32_t op1 = YCPUFromOperand(dest);
  const uint32_t op2 = YCPUFromOperandValue(src_value);
  const uint32_t result = op1 - op2;
  YCPUWriteOperand(ctx, dest, result);
  YCPUSetFlagsAfterSub(ctx->cpu, ctx->metadata->width, op1, op2, result);
  return Y_CPU_INSTRUCTION_EXECUTED;
}

// SUB r/m8, r8
// SUB r/m16, r16
Y_MODULE_PRIVATE Y_HOT YCPUInstructionResult
YCPUExecuteSubRegisterFromRegisterOrMemory(const YCPUInstructionContext* ctx) {
  YCPUOperand dest;
  YCPUReadRegisterOrMemoryOperand(ctx, &dest);
  YCPUOperand src;
  YCPUReadRegisterOperand(ctx, &src);
  return YCPUExecuteSub(ctx, &dest, src.value);
}

// SUB r8, r/m8
// SUB r16, r/m16
Y_MODULE_PRIVATE Y_HOT YCPUInstructionResult
YCPUExecuteSubRegisterOrMemoryFromRegister(const YCPUInstructionContext* ctx) {
  YCPUOperand dest;
  YCPUReadRegisterOperand(ctx, &dest);
  YCPUOperand src;
  YCPUReadRegisterOrMemoryOperand(ctx, &src);
  return YCPUExecuteSub(ctx, &dest, src.value);
}

// SUB AL, imm8
// SUB AX, imm16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteSubImmediateFromALOrAX(const YCPUInstructionContext* ctx) {
  YCPUOperand dest;
  YCPUReadRegisterOperandForRegisterIndex(ctx, Y_CPU_AX, &dest);
  YCPUOperandValue src_value = YCPUReadImmediate(ctx);
  return YCPUExecuteSub(ctx, &dest, src_value);
}

// Common logic for SBB instructions
Y_MODULE_PRIVATE YCPUInstructionResult YCPUExecuteSubWithBorrow(
    const YCPUInstructionContext* ctx, YCPUOperand* dest,
    YCPUOperandValue src_value) {
  const uint32_t op1 = YCPUFromOperand(dest);
  const uint32_t op2 = YCPUFromOperandValue(src_value);
  const uint32_t borrow = (uint32_t)YCPUGetFlag(ctx->cpu, Y_CPU_CF);
  const uint32_t result = op1 - op2 - borrow;
  YCPUWriteOperand(ctx, dest, result);
  YCPUSetFlagsAfterSub(ctx->cpu, ctx->metadata->width, op1, op2, result);
  return Y_CPU_INSTRUCTION_EXECUTED;
}

// SBB r/m8, r8
// SBB r/m16, r16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteSubRegisterFromRegisterOrMemoryWithBorrow(
    const YCPUInstructionContext* ctx) {
  YCPUOperand dest;
  YCPUReadRegisterOrMemoryOperand(ctx, &dest);
  YCPUOperand src;
  YCPUReadRegisterOperand(ctx, &src);
  return YCPUExecuteSubWithBorrow(ctx, &dest, src.value);
}

// SBB r8, r/m8
// SBB r16, r/m16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteSubRegisterOrMemoryFromRegisterWithBorrow(
    const YCPUInstructionContext* ctx) {
  YCPUOperand dest;
  YCPUReadRegisterOperand(ctx, &dest);
  YCPUOperand src;
  YCPUReadRegisterOrMemoryOperand(ctx, &src);
  return YCPUExecuteSubWithBorrow(ctx, &dest, src.value);
}

// SBB AL, imm8
// SBB AX, imm16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteSubImmediateFromALOrAXWithBorrow(const YCPUInstructionContext* ctx) {
  YCPUOperand dest;
  YCPUReadRegisterOperandForRegisterIndex(ctx, Y_CPU_AX, &dest);
  YCPUOperandValue src_value = YCPUReadImmediate(ctx);
  return YCPUExecuteSubWithBorrow(ctx, &dest, src_value);
}

// Common logic for DEC instructions
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteDec(const YCPUInstructionContext* ctx, YCPUOperand* dest) {
  const uint32_t op1 = YCPUFromOperand(dest);
  const uint32_t result = op1 - 1u;
  YCPUWriteOperand(ctx, dest, result);
  YCPUSetFlagsAfterDec(ctx->cpu, ctx->metadata->width, op1, result);
  return Y_CPU_INSTRUCTION_EXECUTED;
}

// DEC AX/CX/DX/BX/SP/BP/SI/DI
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteDecRegister(const YCPUInstructionContext* ctx) {
  const YCPURegisterIndex register_index =
      (YCPURegisterIndex)(ctx->instruction->opcode - 0x48);
  const uint32_t op1 = ctx->cpu->registers[register_index];
  const uint32_t result = op1 - 1u;
  ctx->cpu->registers[register_index] = (uint16_t)result;
  YCPUSetFlagsAfterDec(ctx->cpu, Y_CPU_WORD, op1, result);
  return Y_CPU_INSTRUCTION_EXECUTED;
}
