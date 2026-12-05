#ifndef YAX86_CPU_TYPES_H
#define YAX86_CPU_TYPES_H

#ifndef YAX86_IMPLEMENTATION
#include "public.h"
#endif  // YAX86_IMPLEMENTATION

// Data width helpers.

// Data widths supported by the 8086 CPU.
typedef enum YCPUWidth {
  Y_CPU_BYTE = 0,
  Y_CPU_WORD,
} YCPUWidth;

enum {
  // Number of data width types.
  Y_CPU_NUM_WIDTHS = Y_CPU_WORD + 1,
};

enum {
  // How many bytes a segment addresses. An offset is 16 bits and wraps within
  // its segment where a linear address does not, so this is where anything
  // walking memory through an offset has to stop.
  Y_CPU_SEGMENT_SIZE = 0x10000,
};

// Bitmask to extract the sign bit of a value.
Y_MODULE_PRIVATE_HEADER const uint32_t YCPUSignBit[Y_CPU_NUM_WIDTHS] = {
    1 << 7,   // Y_CPU_BYTE
    1 << 15,  // Y_CPU_WORD
};

// Maximum unsigned value for each data width.
Y_MODULE_PRIVATE_HEADER const uint32_t YCPUMaxValue[Y_CPU_NUM_WIDTHS] = {
    0xFF,   // Y_CPU_BYTE
    0xFFFF  // Y_CPU_WORD
};

// Maximum signed value for each data width.
Y_MODULE_PRIVATE_HEADER const int32_t YCPUMaxSignedValue[Y_CPU_NUM_WIDTHS] = {
    0x7F,   // Y_CPU_BYTE
    0x7FFF  // Y_CPU_WORD
};

// Minimum signed value for each data width.
Y_MODULE_PRIVATE_HEADER const int32_t YCPUMinSignedValue[Y_CPU_NUM_WIDTHS] = {
    -0x80,   // Y_CPU_BYTE
    -0x8000  // Y_CPU_WORD
};

// Number of bytes in each data width.
Y_MODULE_PRIVATE_HEADER const uint8_t YCPUNumBytes[Y_CPU_NUM_WIDTHS] = {
    1,  // Y_CPU_BYTE
    2,  // Y_CPU_WORD
};

// Number of bits in each data width.
Y_MODULE_PRIVATE_HEADER const uint8_t YCPUNumBits[Y_CPU_NUM_WIDTHS] = {
    8,   // Y_CPU_BYTE
    16,  // Y_CPU_WORD
};

// Operand types.

// The address of a register operand.
typedef struct YCPURegisterAddress {
  // Register index. A uint8_t so the layout does not depend on
  // -fshort-enums.
  uint8_t register_index;
  // Byte offset within the register; only relevant for byte-sized operands.
  // 0 for low byte (AL, CL, DL, BL), 8 for high byte (AH, CH, DH, BH).
  uint8_t byte_offset;
} YCPURegisterAddress;

// The address of a memory operand.
typedef struct YCPUMemoryAddress {
  // Segment register. A uint8_t because YCPUApplySegmentOverride() writes it
  // through a pointer, and an enum's width is the target's business - one byte
  // under -fshort-enums and four otherwise.
  uint8_t segment_register_index;
  // Effective address offset.
  uint16_t offset;
} YCPUMemoryAddress;

// Whether the operand is a register or memory operand.
typedef enum YCPUOperandAddressType {
  Y_CPU_OPERAND_ADDRESS_TYPE_REGISTER = 0,
  Y_CPU_OPERAND_ADDRESS_TYPE_MEMORY,
} YCPUOperandAddressType;

enum {
  // Number of operand address types.
  Y_CPU_NUM_OPERAND_ADDRESS_TYPES = Y_CPU_OPERAND_ADDRESS_TYPE_MEMORY + 1,
};

// Where an operand lives.
//
// Four bytes, which is the largest a composite AAPCS returns in a register
// rather than through memory.
typedef struct YCPUOperandAddress {
  // Y_CPU_OPERAND_ADDRESS_TYPE_REGISTER or Y_CPU_OPERAND_ADDRESS_TYPE_MEMORY. A
  // uint8_t rather than the enum to ensure the four byte layout.
  uint8_t type;
  // The register the operand is in, or the segment register it is addressed
  // through.
  uint8_t register_index;
  // The byte within that register - 0 for AL, 8 for AH - or the effective
  // address offset within that segment.
  uint16_t offset;
} YCPUOperandAddress;

// The value of an operand.
//
// A number rather than a struct, because a struct here is a struct on the
// stack: an operand value is produced and consumed on the hottest path in the
// emulator, and one that does not fit in a register travels through memory
// every time it is passed, returned or assigned.
//
// A byte-wide value is held in the low byte with the high byte zero. Every
// path that produces one truncates to a byte, which is what lets a consumer
// widen it by doing nothing. What the type no longer carries is the width, and
// the width is what sign extension needs - so that is passed explicitly, from
// the opcode table entry the caller already has.
typedef uint16_t YCPUOperandValue;

// An operand.
typedef struct YCPUOperand {
  // Address of the operand.
  YCPUOperandAddress address;
  // Value of the operand.
  YCPUOperandValue value;
} YCPUOperand;

// Specialised execution form selected at decode time and stored in
// YCPUInstruction.form. Zero selects the generic opcode-table path.
typedef enum YCPUInstructionForm {
  Y_CPU_FORM_GENERIC = 0,
  // Jcc rel8 is a single encoding form split into two handlers because the
  // condition codes use different flag tests: 0x60..0x6B / 0x70..0x7B test a
  // single flag bitmask (YCPUFormJccFlagBitmasks[]), while 0x6C..0x6F /
  // 0x7C..0x7F compare SF against OF (plus ZF for JLE/JG).
  Y_CPU_FORM_JCC_UNSIGNED,
  Y_CPU_FORM_JCC_SIGNED,
  // 0x8B mod=3: MOV r16, r16 (reg <- rm)
  Y_CPU_FORM_MOV_R16_R16,
  // 0x89 mod=3: MOV r16, r16 (rm <- reg)
  Y_CPU_FORM_MOV_RM16_R16,
  // 0xB8..0xBF: MOV r16, imm16
  Y_CPU_FORM_MOV_R16_IMM16,
  // 0x50..0x57: PUSH r16
  Y_CPU_FORM_PUSH_R16,
  // 0x58..0x5F: POP r16
  Y_CPU_FORM_POP_R16,
  // 0x83 mod=3 reg=0: ADD r16, simm8
  Y_CPU_FORM_ADD_R16_SIMM8,
  // 0x83 mod=3 reg=5: SUB r16, simm8
  Y_CPU_FORM_SUB_R16_SIMM8,
  // 0x83 mod=3 reg=7: CMP r16, simm8
  Y_CPU_FORM_CMP_R16_SIMM8,
  // 0x84 mod=3: TEST r8, r8
  Y_CPU_FORM_TEST_R8_R8,
  // 0xE8: CALL rel16
  Y_CPU_FORM_CALL_REL16,
  // 0xC1, 0xC3: RET
  Y_CPU_FORM_RET,
  // 0xE2: LOOP rel8
  Y_CPU_FORM_LOOP,
  // 0xEB: JMP rel8
  Y_CPU_FORM_JMP_REL8,
  // 0xA1: MOV AX, moffs16
  Y_CPU_FORM_MOV_AX_MOFFS,
  // 0x8B mod!=3: MOV r16, m16
  Y_CPU_FORM_MOV_R16_M16,
  // 0x89 mod!=3: MOV m16, r16
  Y_CPU_FORM_MOV_M16_R16,
  // 0x8A mod!=3: MOV r8, m8
  Y_CPU_FORM_MOV_R8_M8,
  // 0x88 mod!=3: MOV m8, r8
  Y_CPU_FORM_MOV_M8_R8,
  // 0x8E mod!=3: MOV Sreg, m16
  Y_CPU_FORM_MOV_SREG_M16,
  // 0xC7 mod!=3: MOV m16, imm16
  Y_CPU_FORM_MOV_M16_IMM16,
  // 0xC6 mod!=3: MOV m8, imm8
  Y_CPU_FORM_MOV_M8_IMM8,
  // 0xC4, 0xC5 mod!=3: LES / LDS r16, m32
  Y_CPU_FORM_LOAD_SEGMENT_PTR,
  // 0x8D mod!=3: LEA r16, m
  Y_CPU_FORM_LEA,
  // 0x06, 0x0E, 0x16, 0x1E: PUSH Sreg
  Y_CPU_FORM_PUSH_SREG,
  // 0x07, 0x0F, 0x17, 0x1F: POP Sreg
  Y_CPU_FORM_POP_SREG,
  // 0xFF mod!=3 reg=6,7: PUSH m16
  Y_CPU_FORM_PUSH_M16,
  // 0xC9, 0xCB: RETF
  Y_CPU_FORM_RETF,
  // 0x2B mod!=3: SUB r16, m16
  Y_CPU_FORM_SUB_R16_M16,
  // 0x03 mod!=3: ADD r16, m16
  Y_CPU_FORM_ADD_R16_M16,
  // 0x3B mod!=3: CMP r16, m16
  Y_CPU_FORM_CMP_R16_M16,
  // 0x39 mod!=3: CMP m16, r16
  Y_CPU_FORM_CMP_M16_R16,
  // 0x3A mod!=3: CMP r8, m8
  Y_CPU_FORM_CMP_R8_M8,
  // 0x38 mod!=3: CMP m8, r8
  Y_CPU_FORM_CMP_M8_R8,
  // 0x83 mod!=3 reg=7: CMP m16, simm8
  Y_CPU_FORM_CMP_M16_SIMM8,
  // 0x80, 0x82 mod!=3 reg=7: CMP m8, imm8
  Y_CPU_FORM_CMP_M8_IMM8,
  // 0xFF mod!=3 reg=0: INC m16
  Y_CPU_FORM_INC_M16,
  // 0xAD (no REP): LODSW
  Y_CPU_FORM_LODSW,
  // 0xAB (no REP): STOSW
  Y_CPU_FORM_STOSW,
  // 0x01, 0x03 mod=3: ADD r16, r16
  Y_CPU_FORM_ADD_R16_R16,
  // 0x29, 0x2B mod=3: SUB r16, r16
  Y_CPU_FORM_SUB_R16_R16,
  // 0x39, 0x3B mod=3: CMP r16, r16
  Y_CPU_FORM_CMP_R16_R16,
  // 0x09, 0x0B mod=3: OR r16, r16
  Y_CPU_FORM_OR_R16_R16,
  // 0x31, 0x33 mod=3: XOR r16, r16
  Y_CPU_FORM_XOR_R16_R16,
  // 0x00, 0x02 mod=3: ADD r8, r8
  Y_CPU_FORM_ADD_R8_R8,
  // 0x30, 0x32 mod=3: XOR r8, r8
  Y_CPU_FORM_XOR_R8_R8,
  // 0x88, 0x8A mod=3: MOV r8, r8
  Y_CPU_FORM_MOV_R8_R8,
  // 0xB0..0xB7: MOV r8, imm8
  Y_CPU_FORM_MOV_R8_IMM8,
  // 0x8E mod=3: MOV Sreg, r16
  Y_CPU_FORM_MOV_SREG_R16,
  // 0x8C mod=3: MOV r16, Sreg
  Y_CPU_FORM_MOV_R16_SREG,
  // 0x3C: CMP AL, imm8
  Y_CPU_FORM_CMP_AL_IMM8,
  // 0x3D: CMP AX, imm16
  Y_CPU_FORM_CMP_AX_IMM16,
  // 0x05: ADD AX, imm16
  Y_CPU_FORM_ADD_AX_IMM16,
  // 0x83 mod=3 reg=2: ADC r16, simm8
  Y_CPU_FORM_ADC_R16_SIMM8,
  // 0x83 mod=3 reg=3: SBB r16, simm8
  Y_CPU_FORM_SBB_R16_SIMM8,
  // 0x40..0x47: INC r16
  Y_CPU_FORM_INC_R16,
  // 0x48..0x4F: DEC r16
  Y_CPU_FORM_DEC_R16,
  // 0x98: CBW
  Y_CPU_FORM_CBW,
  // 0xF8..0xFD: CLC, STC, CLI, STI, CLD, STD
  Y_CPU_FORM_SET_CLEAR_FLAG,
  // 0xD1 mod=3 reg=4: SHL r16, 1
  Y_CPU_FORM_SHL_R16_1,
  // 0xD0 mod=3 reg=5: SHR r8, 1
  Y_CPU_FORM_SHR_R8_1,
  // 0x11, 0x13 mod=3: ADC r16, r16
  Y_CPU_FORM_ADC_R16_R16,
  // 0x19, 0x1B mod=3: SBB r16, r16
  Y_CPU_FORM_SBB_R16_R16,
  // 0xA8: TEST AL, imm8
  Y_CPU_FORM_TEST_AL_IMM8,
  // 0x80, 0x82 mod=3 reg=7: CMP r8, imm8
  Y_CPU_FORM_CMP_R8_IMM8,
  // 0x90..0x97: XCHG AX, r16 (0x90 is NOP)
  Y_CPU_FORM_XCHG_AX_R16,
  // 0x86 mod=3: XCHG r8, r8
  Y_CPU_FORM_XCHG_R8_R8,
  // 0x9C: PUSHF
  Y_CPU_FORM_PUSHF,
  // 0x9D: POPF
  Y_CPU_FORM_POPF,
  // 0x9A: CALL far ptr16:16
  Y_CPU_FORM_CALL_FAR,
  // 0xE9: JMP rel16
  Y_CPU_FORM_JMP_REL16,
  // 0xD1 mod=3 reg=5: SHR r16, 1
  Y_CPU_FORM_SHR_R16_1,
  // 0xD1 mod=3 reg=2: RCL r16, 1
  Y_CPU_FORM_RCL_R16_1,
  // 0xD0 mod=3 reg=4: SHL r8, 1
  Y_CPU_FORM_SHL_R8_1,
  // 0xF7 mod=3 reg=2: NOT r16
  Y_CPU_FORM_NOT_R16,
  // 0xF7 mod=3 reg=4: MUL r16
  Y_CPU_FORM_MUL_R16,
  // 0xF7 mod!=3 reg=5: IMUL m16
  Y_CPU_FORM_IMUL_M16,
  Y_CPU_NUM_FORMS,
} YCPUInstructionForm;

// Instruction types.

struct YCPUOpcodeMetadata;

// Context during instruction execution.
typedef struct {
  YCPUState* cpu;
  const YCPUInstruction* instruction;
  const struct YCPUOpcodeMetadata* metadata;
} YCPUInstructionContext;

// Handler function for an opcode.
typedef YCPUInstructionResult (*YCPUOpcodeHandler)(
    const YCPUInstructionContext* context);

// An entry in the opcode lookup table.
typedef struct YCPUOpcodeMetadata {
  // What the instruction costs before the effective address computation and
  // its time on the data bus - see cycles.c for how the three fit together.
  uint8_t base_cycles;

  // Instruction has ModR/M byte.
  bool has_modrm;

  // Number of immediate data bytes: 0, 1, 2, or 4.
  uint8_t immediate_size;

  // Width of the instruction's operands.
  YCPUWidth width : 8;

  // Handler function.
  YCPUOpcodeHandler handler;
} YCPUOpcodeMetadata;

#endif  // YAX86_CPU_TYPES_H
