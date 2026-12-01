#ifndef YAX86_IMPLEMENTATION
#include "../util/common.h"
#include "instructions.h"
#include "operands.h"
#include "types.h"
#endif  // YAX86_IMPLEMENTATION

// ============================================================================
// ADD, ADC, and INC instructions
// ============================================================================

// Common logic for ADD instructions
Y_MODULE_PRIVATE YCPUInstructionResult YCPUExecuteAdd(
    const YCPUInstructionContext* ctx, YCPUOperand* dest,
    YCPUOperandValue src_value) {
  const uint32_t op1 = YCPUFromOperand(dest);
  const uint32_t op2 = YCPUFromOperandValue(src_value);
  const uint32_t result = op1 + op2;
  YCPUWriteOperand(ctx, dest, result);
  YCPUSetFlagsAfterAdd(ctx->cpu, ctx->metadata->width, op1, op2, result);
  return Y_CPU_INSTRUCTION_EXECUTED;
}

// ADD r/m8, r8
// ADD r/m16, r16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteAddRegisterToRegisterOrMemory(const YCPUInstructionContext* ctx) {
  YCPUOperand dest;
  YCPUReadRegisterOrMemoryOperand(ctx, &dest);
  YCPUOperand src;
  YCPUReadRegisterOperand(ctx, &src);
  return YCPUExecuteAdd(ctx, &dest, src.value);
}

// ADD r8, r/m8
// ADD r16, r/m16
Y_MODULE_PRIVATE Y_HOT YCPUInstructionResult
YCPUExecuteAddRegisterOrMemoryToRegister(const YCPUInstructionContext* ctx) {
  YCPUOperand dest;
  YCPUReadRegisterOperand(ctx, &dest);
  YCPUOperand src;
  YCPUReadRegisterOrMemoryOperand(ctx, &src);
  return YCPUExecuteAdd(ctx, &dest, src.value);
}

// ADD AL, imm8
// ADD AX, imm16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteAddImmediateToALOrAX(const YCPUInstructionContext* ctx) {
  YCPUOperand dest;
  YCPUReadRegisterOperandForRegisterIndex(ctx, Y_CPU_AX, &dest);
  YCPUOperandValue src_value = YCPUReadImmediate(ctx);
  return YCPUExecuteAdd(ctx, &dest, src_value);
}

// Common logic for ADC instructions
Y_MODULE_PRIVATE Y_HOT YCPUInstructionResult YCPUExecuteAddWithCarry(
    const YCPUInstructionContext* ctx, YCPUOperand* dest,
    YCPUOperandValue src_value) {
  const uint32_t op1 = YCPUFromOperand(dest);
  const uint32_t op2 = YCPUFromOperandValue(src_value);
  const uint32_t carry = (uint32_t)YCPUGetFlag(ctx->cpu, Y_CPU_CF);
  const uint32_t result = op1 + op2 + carry;
  YCPUWriteOperand(ctx, dest, result);
  YCPUSetFlagsAfterAdd(ctx->cpu, ctx->metadata->width, op1, op2, result);
  return Y_CPU_INSTRUCTION_EXECUTED;
}

// ADC r/m8, r8
// ADC r/m16, r16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteAddRegisterToRegisterOrMemoryWithCarry(
    const YCPUInstructionContext* ctx) {
  YCPUOperand dest;
  YCPUReadRegisterOrMemoryOperand(ctx, &dest);
  YCPUOperand src;
  YCPUReadRegisterOperand(ctx, &src);
  return YCPUExecuteAddWithCarry(ctx, &dest, src.value);
}
// ADC r8, r/m8
// ADC r16, r/m16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteAddRegisterOrMemoryToRegisterWithCarry(
    const YCPUInstructionContext* ctx) {
  YCPUOperand dest;
  YCPUReadRegisterOperand(ctx, &dest);
  YCPUOperand src;
  YCPUReadRegisterOrMemoryOperand(ctx, &src);
  return YCPUExecuteAddWithCarry(ctx, &dest, src.value);
}

// ADC AL, imm8
// ADC AX, imm16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteAddImmediateToALOrAXWithCarry(const YCPUInstructionContext* ctx) {
  YCPUOperand dest;
  YCPUReadRegisterOperandForRegisterIndex(ctx, Y_CPU_AX, &dest);
  YCPUOperandValue src_value = YCPUReadImmediate(ctx);
  return YCPUExecuteAddWithCarry(ctx, &dest, src_value);
}

// Common logic for INC instructions
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteInc(const YCPUInstructionContext* ctx, YCPUOperand* dest) {
  const uint32_t op1 = YCPUFromOperand(dest);
  const uint32_t result = op1 + 1u;
  YCPUWriteOperand(ctx, dest, result);
  YCPUSetFlagsAfterInc(ctx->cpu, ctx->metadata->width, op1, result);
  return Y_CPU_INSTRUCTION_EXECUTED;
}

// INC AX/CX/DX/BX/SP/BP/SI/DI
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteIncRegister(const YCPUInstructionContext* ctx) {
  const YCPURegisterIndex register_index =
      (YCPURegisterIndex)(ctx->instruction->opcode - 0x40);
  const uint32_t op1 = ctx->cpu->registers[register_index];
  const uint32_t result = op1 + 1u;
  ctx->cpu->registers[register_index] = (uint16_t)result;
  YCPUSetFlagsAfterInc(ctx->cpu, Y_CPU_WORD, op1, result);
  return Y_CPU_INSTRUCTION_EXECUTED;
}
