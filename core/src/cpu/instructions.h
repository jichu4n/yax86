#ifndef YAX86_CPU_INSTRUCTIONS_H
#define YAX86_CPU_INSTRUCTIONS_H

#ifndef YAX86_IMPLEMENTATION
#include "../util/common.h"
#include "public.h"
#include "types.h"
#endif  // YAX86_IMPLEMENTATION

// ============================================================================
// Helpers - instructions_helpers.h
// ============================================================================

// Set common CPU flags (ZF, SF, PF) after an instruction.
Y_MODULE_PRIVATE void YCPUSetCommonFlags(
    YCPUState* cpu, YCPUWidth width, uint32_t result);

// Set CPU flags after a boolean instruction (AND, OR, XOR, TEST): ZF, SF, PF
// from result, CF and OF cleared.
Y_MODULE_PRIVATE void YCPUSetFlagsAfterBoolean(
    YCPUState* cpu, YCPUWidth width, uint32_t result);

// Set CPU flags after an ADD or ADC instruction (ZF, SF, PF, AF, OF, CF).
Y_MODULE_PRIVATE void YCPUSetFlagsAfterAdd(
    YCPUState* cpu, YCPUWidth width, uint32_t op1, uint32_t op2,
    uint32_t result);

// Set CPU flags after an INC instruction (ZF, SF, PF, AF, OF; preserves CF).
Y_MODULE_PRIVATE void YCPUSetFlagsAfterInc(
    YCPUState* cpu, YCPUWidth width, uint32_t op1, uint32_t result);

// Set CPU flags after a SUB, SBB, CMP, or NEG instruction (ZF, SF, PF, AF, OF,
// CF).
Y_MODULE_PRIVATE void YCPUSetFlagsAfterSub(
    YCPUState* cpu, YCPUWidth width, uint32_t op1, uint32_t op2,
    uint32_t result);

// Set CPU flags after a DEC instruction (ZF, SF, PF, AF, OF; preserves CF).
Y_MODULE_PRIVATE void YCPUSetFlagsAfterDec(
    YCPUState* cpu, YCPUWidth width, uint32_t op1, uint32_t result);

// Set CPU flags after a shift instruction (SHL, SHR, SAR): ZF, SF, PF, CF, OF.
Y_MODULE_PRIVATE void YCPUSetFlagsAfterShift(
    YCPUState* cpu, YCPUWidth width, uint32_t result, bool carry,
    bool overflow);

// Set carry and overflow flags (ROL, ROR, RCL, RCR, MUL, IMUL).
Y_MODULE_PRIVATE void YCPUSetCarryAndOverflowFlags(
    YCPUState* cpu, bool carry, bool overflow);

// Replace all six arithmetic flags (CF, PF, AF, ZF, SF, OF) with a constant
// combination of flag bits (SETMO, AAM divide by zero).
Y_MODULE_PRIVATE void YCPUSetArithmeticFlags(YCPUState* cpu, uint16_t flags);

// Apply the bits that are not flags to a value on its way into the flags
// register. POPF, IRET and SAHF all load flags from somewhere the guest
// controls, and none of them can change these bits.
Y_MODULE_PRIVATE uint16_t YCPUToFlagsRegisterValue(uint16_t value);

// Write a word where the stack pointer already points. The caller is
// responsible for having made room for it.
Y_MODULE_PRIVATE void YCPUWriteToStackTop(
    YCPUState* cpu, YCPUOperandValue value);
// Push a value the caller has already worked out onto the stack - a return
// address, the flags, a segment register. Use this wherever the value does not
// depend on the stack pointer.
Y_MODULE_PRIVATE void YCPUPushValue(YCPUState* cpu, YCPUOperandValue value);
// Push a PUSH instruction's source operand onto the stack. The operand is
// taken as of after the stack pointer has moved, rather than as of the start
// of the instruction, which is what makes PUSH SP store the decremented value.
Y_MODULE_PRIVATE void YCPUPushSourceOperand(
    YCPUState* cpu, const YCPUOperand* src);
// Pop a value from the stack.
Y_MODULE_PRIVATE YCPUOperandValue YCPUPop(YCPUState* cpu);

// Dummy instruction for unsupported opcodes.
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteNoOp(const YCPUInstructionContext* ctx);
// Handler for the opcode bytes that are prefixes rather than instructions.
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteInvalidOpcode(const YCPUInstructionContext* ctx);

// ============================================================================
// Opcode table - YCPUOpcodeTable.h
// ============================================================================

// Global opcode metadata lookup table.
#ifndef YAX86_IMPLEMENTATION
extern const YCPUOpcodeMetadata YCPUOpcodeTable[256];
#endif  // YAX86_IMPLEMENTATION

// ============================================================================
// Move instructions - instructions_mov.h
// ============================================================================

// MOV r/m8, r8
// MOV r/m16, r16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteMoveRegisterToRegisterOrMemory(const YCPUInstructionContext* ctx);
// MOV r8, r/m8
// MOV r16, r/m16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteMoveRegisterOrMemoryToRegister(const YCPUInstructionContext* ctx);
// MOV r/m16, sreg
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteMoveSegmentRegisterToRegisterOrMemory(
    const YCPUInstructionContext* ctx);
// MOV sreg, r/m16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteMoveRegisterOrMemoryToSegmentRegister(
    const YCPUInstructionContext* ctx);
// MOV AX/CX/DX/BX/SP/BP/SI/DI, imm16
// MOV AH/AL/CH/CL/DH/DL/BH/BL, imm8
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteMoveImmediateToRegister(const YCPUInstructionContext* ctx);
// MOV AL, moffs16
// MOV AX, moffs16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteMoveMemoryOffsetToALOrAX(const YCPUInstructionContext* ctx);
// MOV moffs16, AL
// MOV moffs16, AX
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteMoveALOrAXToMemoryOffset(const YCPUInstructionContext* ctx);
// MOV r/m8, imm8
// MOV r/m16, imm16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteMoveImmediateToRegisterOrMemory(const YCPUInstructionContext* ctx);
// XCHG AX, AX/CX/DX/BX/SP/BP/SI/DI
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteExchangeRegister(const YCPUInstructionContext* ctx);
// XCHG r/m8, r8
// XCHG r/m16, r16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteExchangeRegisterOrMemory(const YCPUInstructionContext* ctx);
// XLAT
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteTranslateByte(const YCPUInstructionContext* ctx);

// ============================================================================
// LEA instructions - instructions_lea.h
// ============================================================================

// LEA r16, m
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteLoadEffectiveAddress(const YCPUInstructionContext* ctx);
// LES r16, m
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteLoadESWithPointer(const YCPUInstructionContext* ctx);
// LDS r16, m
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteLoadDSWithPointer(const YCPUInstructionContext* ctx);

// ============================================================================
// Addition instructions - instructions_add.h
// ============================================================================

// Common logic for ADD instructions
Y_MODULE_PRIVATE YCPUInstructionResult YCPUExecuteAdd(
    const YCPUInstructionContext* ctx, YCPUOperand* dest,
    YCPUOperandValue src_value);
// Common logic for INC instructions
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteInc(const YCPUInstructionContext* ctx, YCPUOperand* dest);
// Common logic for ADC instructions
Y_MODULE_PRIVATE YCPUInstructionResult YCPUExecuteAddWithCarry(
    const YCPUInstructionContext* ctx, YCPUOperand* dest,
    YCPUOperandValue src_value);

// ADD r/m8, r8
// ADD r/m16, r16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteAddRegisterToRegisterOrMemory(const YCPUInstructionContext* ctx);
// ADD r8, r/m8
// ADD r16, r/m16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteAddRegisterOrMemoryToRegister(const YCPUInstructionContext* ctx);
// ADD AL, imm8
// ADD AX, imm16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteAddImmediateToALOrAX(const YCPUInstructionContext* ctx);
// ADC r/m8, r8
// ADC r/m16, r16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteAddRegisterToRegisterOrMemoryWithCarry(
    const YCPUInstructionContext* ctx);
// ADC r8, r/m8
// ADC r16, r/m16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteAddRegisterOrMemoryToRegisterWithCarry(
    const YCPUInstructionContext* ctx);
// ADC AL, imm8
// ADC AX, imm16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteAddImmediateToALOrAXWithCarry(const YCPUInstructionContext* ctx);
// INC AX/CX/DX/BX/SP/BP/SI/DI
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteIncRegister(const YCPUInstructionContext* ctx);

// ============================================================================
// Subtraction instructions - instructions_sub.c
// ============================================================================

// Common logic for SUB instructions
Y_MODULE_PRIVATE YCPUInstructionResult YCPUExecuteSub(
    const YCPUInstructionContext* ctx, YCPUOperand* dest,
    YCPUOperandValue src_value);
// Common logic for SBB instructions
Y_MODULE_PRIVATE YCPUInstructionResult YCPUExecuteSubWithBorrow(
    const YCPUInstructionContext* ctx, YCPUOperand* dest,
    YCPUOperandValue src_value);
// Common logic for DEC instructions
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteDec(const YCPUInstructionContext* ctx, YCPUOperand* dest);

// SUB r/m8, r8
// SUB r/m16, r16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteSubRegisterFromRegisterOrMemory(const YCPUInstructionContext* ctx);
// SUB r8, r/m8
// SUB r16, r/m16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteSubRegisterOrMemoryFromRegister(const YCPUInstructionContext* ctx);
// SUB AL, imm8
// SUB AX, imm16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteSubImmediateFromALOrAX(const YCPUInstructionContext* ctx);
// SBB r/m8, r8
// SBB r/m16, r16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteSubRegisterFromRegisterOrMemoryWithBorrow(
    const YCPUInstructionContext* ctx);
// SBB r8, r/m8
// SBB r16, r/m16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteSubRegisterOrMemoryFromRegisterWithBorrow(
    const YCPUInstructionContext* ctx);
// SBB AL, imm8
// SBB AX, imm16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteSubImmediateFromALOrAXWithBorrow(const YCPUInstructionContext* ctx);
// DEC AX/CX/DX/BX/SP/BP/SI/DI
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteDecRegister(const YCPUInstructionContext* ctx);

// ============================================================================
// Sign extension instructions - instructions_sign_ext.c
// ============================================================================

// CBW
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteCbw(const YCPUInstructionContext* ctx);
// CWD
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteCwd(const YCPUInstructionContext* ctx);

// ============================================================================
// CMP instructions - instructions_cmp.c
// ============================================================================

// Common logic for CMP instructions. Computes dest - src and sets flags.
Y_MODULE_PRIVATE YCPUInstructionResult YCPUExecuteCmp(
    const YCPUInstructionContext* ctx, YCPUOperand* dest,
    YCPUOperandValue src_value);

// CMP r/m8, r8
// CMP r/m16, r16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteCmpRegisterToRegisterOrMemory(const YCPUInstructionContext* ctx);
// CMP r8, r/m8
// CMP r16, r/m16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteCmpRegisterOrMemoryToRegister(const YCPUInstructionContext* ctx);
// CMP AL, imm8
// CMP AX, imm16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteCmpImmediateToALOrAX(const YCPUInstructionContext* ctx);

// ============================================================================
// Boolean instructions - instructions_bool.c
// ============================================================================

// Common logic for AND instructions.
Y_MODULE_PRIVATE YCPUInstructionResult YCPUExecuteBooleanAnd(
    const YCPUInstructionContext* ctx, YCPUOperand* dest,
    YCPUOperandValue src_value);
// Common logic for OR instructions.
Y_MODULE_PRIVATE YCPUInstructionResult YCPUExecuteBooleanOr(
    const YCPUInstructionContext* ctx, YCPUOperand* dest,
    YCPUOperandValue src_value);
// Common logic for XOR instructions.
Y_MODULE_PRIVATE YCPUInstructionResult YCPUExecuteBooleanXor(
    const YCPUInstructionContext* ctx, YCPUOperand* dest,
    YCPUOperandValue src_value);
// Common logic for TEST instructions.
Y_MODULE_PRIVATE YCPUInstructionResult YCPUExecuteTest(
    const YCPUInstructionContext* ctx, YCPUOperand* dest,
    YCPUOperandValue src_value);

// AND r/m8, r8
// AND r/m16, r16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteBooleanAndRegisterToRegisterOrMemory(
    const YCPUInstructionContext* ctx);
// AND r8, r/m8
// AND r16, r/m16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteBooleanAndRegisterOrMemoryToRegister(
    const YCPUInstructionContext* ctx);
// AND AL, imm8
// AND AX, imm16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteBooleanAndImmediateToALOrAX(const YCPUInstructionContext* ctx);
// OR r/m8, r8
// OR r/m16, r16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteBooleanOrRegisterToRegisterOrMemory(
    const YCPUInstructionContext* ctx);
// OR r8, r/m8
// OR r16, r/m16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteBooleanOrRegisterOrMemoryToRegister(
    const YCPUInstructionContext* ctx);
// OR AL, imm8
// OR AX, imm16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteBooleanOrImmediateToALOrAX(const YCPUInstructionContext* ctx);
// XOR r/m8, r8
// XOR r/m16, r16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteBooleanXorRegisterToRegisterOrMemory(
    const YCPUInstructionContext* ctx);
// XOR r8, r/m8
// XOR r16, r/m16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteBooleanXorRegisterOrMemoryToRegister(
    const YCPUInstructionContext* ctx);
// XOR AL, imm8
// XOR AX, imm16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteBooleanXorImmediateToALOrAX(const YCPUInstructionContext* ctx);
// TEST r/m8, r8
// TEST r/m16, r16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteTestRegisterToRegisterOrMemory(const YCPUInstructionContext* ctx);
// TEST AL, imm8
// TEST AX, imm16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteTestImmediateToALOrAX(const YCPUInstructionContext* ctx);

// ============================================================================
// Control flow instructions - instructions_ctrl_flow.c
// ============================================================================

// Common logic for far jumps.
Y_MODULE_PRIVATE YCPUInstructionResult YCPUExecuteFarJump(
    const YCPUInstructionContext* ctx, YCPUOperandValue segment,
    YCPUOperandValue offset);
// Common logic for far calls.
Y_MODULE_PRIVATE YCPUInstructionResult YCPUExecuteFarCall(
    const YCPUInstructionContext* ctx, YCPUOperandValue segment,
    YCPUOperandValue offset);
// Common logic for returning from an interrupt.
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteReturnFromInterrupt(YCPUState* cpu);

// JMP rel8
// JMP rel16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteShortOrNearJump(const YCPUInstructionContext* ctx);
// JMP ptr16:16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteDirectFarJump(const YCPUInstructionContext* ctx);
// Unsigned conditional jumps.
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteUnsignedConditionalJump(const YCPUInstructionContext* ctx);
// JL/JGNE and JNL/JGE
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteSignedConditionalJumpJLOrJNL(const YCPUInstructionContext* ctx);
// JLE/JG and JNLE/JG
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteSignedConditionalJumpJLEOrJNLE(const YCPUInstructionContext* ctx);
// LOOP rel8
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteLoop(const YCPUInstructionContext* ctx);
// LOOPZ rel8
// LOOPNZ rel8
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteLoopZOrNZ(const YCPUInstructionContext* ctx);
// JCXZ rel8
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteJumpIfCXIsZero(const YCPUInstructionContext* ctx);
// CALL rel16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteDirectNearCall(const YCPUInstructionContext* ctx);
// CALL ptr16:16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteDirectFarCall(const YCPUInstructionContext* ctx);
// RET
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteNearReturn(const YCPUInstructionContext* ctx);
// RET imm16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteNearReturnAndPop(const YCPUInstructionContext* ctx);
// RETF
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteFarReturn(const YCPUInstructionContext* ctx);
// RETF imm16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteFarReturnAndPop(const YCPUInstructionContext* ctx);
// IRET
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteIret(const YCPUInstructionContext* ctx);
// INT 3
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteInt3(const YCPUInstructionContext* ctx);
// INTO
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteInto(const YCPUInstructionContext* ctx);
// INT n
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteIntN(const YCPUInstructionContext* ctx);
// HLT
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteHlt(const YCPUInstructionContext* ctx);

// ============================================================================
// Stack instructions - instructions_stack.c
// ============================================================================

// PUSH AX/CX/DX/BX/SP/BP/SI/DI
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecutePushRegister(const YCPUInstructionContext* ctx);
// POP AX/CX/DX/BX/SP/BP/SI/DI
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecutePopRegister(const YCPUInstructionContext* ctx);
// PUSH ES/CS/SS/DS
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecutePushSegmentRegister(const YCPUInstructionContext* ctx);
// POP ES/CS/SS/DS
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecutePopSegmentRegister(const YCPUInstructionContext* ctx);
// PUSHF
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecutePushFlags(const YCPUInstructionContext* ctx);
// POPF
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecutePopFlags(const YCPUInstructionContext* ctx);
// POP r/m16
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecutePopRegisterOrMemory(const YCPUInstructionContext* ctx);
// LAHF
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteLoadAHFromFlags(const YCPUInstructionContext* ctx);
// SAHF
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteStoreAHToFlags(const YCPUInstructionContext* ctx);

// ============================================================================
// Flag manipulation instructions - instructions_flags.c
// ============================================================================

// CLC, STC, CLI, STI, CLD, STD
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteClearOrSetFlag(const YCPUInstructionContext* ctx);
// CMC
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteComplementCarryFlag(const YCPUInstructionContext* ctx);
// SALC
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteSetALFromCarry(const YCPUInstructionContext* ctx);

// ============================================================================
// IN and OUT instructions - instructions_io.c
// ============================================================================

// IN AL, imm8
// IN AX, imm8
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteInImmediate(const YCPUInstructionContext* ctx);
// IN AL, DX
// IN AX, DX
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteInDX(const YCPUInstructionContext* ctx);
// OUT imm8, AL
// OUT imm8, AX
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteOutImmediate(const YCPUInstructionContext* ctx);
// OUT DX, AL
// OUT DX, AX
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteOutDX(const YCPUInstructionContext* ctx);

// ============================================================================
// String instructions - instructions_string.c
// ============================================================================

// MOVS
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteMovs(const YCPUInstructionContext* ctx);
// STOS
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteStos(const YCPUInstructionContext* ctx);
// LODS
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteLods(const YCPUInstructionContext* ctx);
// SCAS
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteScas(const YCPUInstructionContext* ctx);
// CMPS
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteCmps(const YCPUInstructionContext* ctx);

// ============================================================================
// BCD and ASCII arithmetic instructions - instructions_bcd_ascii.c
// ============================================================================

// AAA
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteAaa(const YCPUInstructionContext* ctx);
// AAS
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteAas(const YCPUInstructionContext* ctx);
// AAM
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteAam(const YCPUInstructionContext* ctx);
// AAD
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteAad(const YCPUInstructionContext* ctx);
// DAA
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteDaa(const YCPUInstructionContext* ctx);
// DAS
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteDas(const YCPUInstructionContext* ctx);

// ============================================================================
// Group 1 instructions - instructions_group_1.c
// ============================================================================

// Group 1 instruction handler.
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteGroup1Instruction(const YCPUInstructionContext* ctx);

// Group 1 instruction handler, but sign-extends the 8-bit immediate value.
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteGroup1InstructionWithSignExtension(
    const YCPUInstructionContext* ctx);

// ============================================================================
// Group 2 instructions - instructions_group_2.c
// ============================================================================

// Group 2 shift / rotate by 1.
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteGroup2ShiftOrRotateBy1Instruction(const YCPUInstructionContext* ctx);
// Group 2 shift / rotate by CL.
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteGroup2ShiftOrRotateByCLInstruction(
    const YCPUInstructionContext* ctx);

// ============================================================================
// Group 3 instructions - instructions_group_3.c
// ============================================================================

// Group 3 instruction handler.
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteGroup3Instruction(const YCPUInstructionContext* ctx);

// ============================================================================
// Group 4 instructions - instructions_group_4.c
// ============================================================================

// Group 4 instruction handler.
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteGroup4Instruction(const YCPUInstructionContext* ctx);

// ============================================================================
// Group 5 instructions - instructions_group_5.c
// ============================================================================

// Group 5 instruction handler.
Y_MODULE_PRIVATE YCPUInstructionResult
YCPUExecuteGroup5Instruction(const YCPUInstructionContext* ctx);

#endif  // YAX86_CPU_INSTRUCTIONS_H
