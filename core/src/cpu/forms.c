#ifndef YAX86_IMPLEMENTATION
#include "forms.h"

#include "../util/common.h"
#include "cycles.h"
#include "instructions.h"
#include "operands.h"
#include "public.h"
#include "types.h"
#endif  // YAX86_IMPLEMENTATION

// ============================================================================
// Form classification
// ============================================================================

// Sentinel entries at or above Y_CPU_NUM_FORMS used only inside
// YCPUOpcodeFormTable (never stored in YCPUInstruction.form) to tell
// YCPUClassifyInstructionForm() to inspect ModR/M REG or repetition prefixes.
enum {
  Y_CPU_FORM_CLASSIFY_GROUP_80 = Y_CPU_NUM_FORMS,
  Y_CPU_FORM_CLASSIFY_GROUP_83,
  Y_CPU_FORM_CLASSIFY_GROUP_D0,
  Y_CPU_FORM_CLASSIFY_GROUP_D1,
  Y_CPU_FORM_CLASSIFY_GROUP_F7,
  Y_CPU_FORM_CLASSIFY_GROUP_FF,
  Y_CPU_FORM_CLASSIFY_NON_REP_STOSW,
  Y_CPU_FORM_CLASSIFY_NON_REP_LODSW,
};

// Maps [opcode][is_mod3] to a YCPUInstructionForm or a
// Y_CPU_FORM_CLASSIFY_* sentinel. Opcodes without a ModR/M byte always index
// column 0 (is_mod3 == false).
Y_FILE_PRIVATE const uint8_t YCPUOpcodeFormTable[256][2] = {
    // 0x00 - 0x07
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_ADD_R8_R8},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_ADD_R16_R16},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_ADD_R8_R8},
    {Y_CPU_FORM_ADD_R16_M16, Y_CPU_FORM_ADD_R16_R16},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_ADD_AX_IMM16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_PUSH_SREG, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_POP_SREG, Y_CPU_FORM_GENERIC},
    // 0x08 - 0x0F
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_OR_R16_R16},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_OR_R16_R16},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_PUSH_SREG, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_POP_SREG, Y_CPU_FORM_GENERIC},
    // 0x10 - 0x17
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_ADC_R16_R16},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_ADC_R16_R16},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_PUSH_SREG, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_POP_SREG, Y_CPU_FORM_GENERIC},
    // 0x18 - 0x1F
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_SBB_R16_R16},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_SBB_R16_R16},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_PUSH_SREG, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_POP_SREG, Y_CPU_FORM_GENERIC},
    // 0x20 - 0x27
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    // 0x28 - 0x2F
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_SUB_R16_R16},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_SUB_R16_M16, Y_CPU_FORM_SUB_R16_R16},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    // 0x30 - 0x37
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_XOR_R8_R8},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_XOR_R16_R16},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_XOR_R8_R8},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_XOR_R16_R16},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    // 0x38 - 0x3F
    {Y_CPU_FORM_CMP_M8_R8, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_CMP_M16_R16, Y_CPU_FORM_CMP_R16_R16},
    {Y_CPU_FORM_CMP_R8_M8, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_CMP_R16_M16, Y_CPU_FORM_CMP_R16_R16},
    {Y_CPU_FORM_CMP_AL_IMM8, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_CMP_AX_IMM16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    // 0x40 - 0x47
    {Y_CPU_FORM_INC_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_INC_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_INC_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_INC_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_INC_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_INC_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_INC_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_INC_R16, Y_CPU_FORM_GENERIC},
    // 0x48 - 0x4F
    {Y_CPU_FORM_DEC_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_DEC_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_DEC_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_DEC_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_DEC_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_DEC_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_DEC_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_DEC_R16, Y_CPU_FORM_GENERIC},
    // 0x50 - 0x57
    {Y_CPU_FORM_PUSH_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_PUSH_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_PUSH_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_PUSH_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_PUSH_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_PUSH_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_PUSH_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_PUSH_R16, Y_CPU_FORM_GENERIC},
    // 0x58 - 0x5F
    {Y_CPU_FORM_POP_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_POP_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_POP_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_POP_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_POP_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_POP_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_POP_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_POP_R16, Y_CPU_FORM_GENERIC},
    // 0x60 - 0x67
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    // 0x68 - 0x6F
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_SIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_SIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_SIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_SIGNED, Y_CPU_FORM_GENERIC},
    // 0x70 - 0x77
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    // 0x78 - 0x7F
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_UNSIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_SIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_SIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_SIGNED, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JCC_SIGNED, Y_CPU_FORM_GENERIC},
    // 0x80 - 0x87
    {Y_CPU_FORM_CLASSIFY_GROUP_80, Y_CPU_FORM_CLASSIFY_GROUP_80},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_CLASSIFY_GROUP_80, Y_CPU_FORM_CLASSIFY_GROUP_80},
    {Y_CPU_FORM_CLASSIFY_GROUP_83, Y_CPU_FORM_CLASSIFY_GROUP_83},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_TEST_R8_R8},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_XCHG_R8_R8},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    // 0x88 - 0x8F
    {Y_CPU_FORM_MOV_M8_R8, Y_CPU_FORM_MOV_R8_R8},
    {Y_CPU_FORM_MOV_M16_R16, Y_CPU_FORM_MOV_RM16_R16},
    {Y_CPU_FORM_MOV_R8_M8, Y_CPU_FORM_MOV_R8_R8},
    {Y_CPU_FORM_MOV_R16_M16, Y_CPU_FORM_MOV_R16_R16},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_MOV_R16_SREG},
    {Y_CPU_FORM_LEA, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_MOV_SREG_M16, Y_CPU_FORM_MOV_SREG_R16},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    // 0x90 - 0x97
    {Y_CPU_FORM_XCHG_AX_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_XCHG_AX_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_XCHG_AX_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_XCHG_AX_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_XCHG_AX_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_XCHG_AX_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_XCHG_AX_R16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_XCHG_AX_R16, Y_CPU_FORM_GENERIC},
    // 0x98 - 0x9F
    {Y_CPU_FORM_CBW, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_CALL_FAR, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_PUSHF, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_POPF, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    // 0xA0 - 0xA7
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_MOV_AX_MOFFS, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    // 0xA8 - 0xAF
    {Y_CPU_FORM_TEST_AL_IMM8, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_CLASSIFY_NON_REP_STOSW, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_CLASSIFY_NON_REP_LODSW, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    // 0xB0 - 0xB7
    {Y_CPU_FORM_MOV_R8_IMM8, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_MOV_R8_IMM8, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_MOV_R8_IMM8, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_MOV_R8_IMM8, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_MOV_R8_IMM8, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_MOV_R8_IMM8, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_MOV_R8_IMM8, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_MOV_R8_IMM8, Y_CPU_FORM_GENERIC},
    // 0xB8 - 0xBF
    {Y_CPU_FORM_MOV_R16_IMM16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_MOV_R16_IMM16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_MOV_R16_IMM16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_MOV_R16_IMM16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_MOV_R16_IMM16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_MOV_R16_IMM16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_MOV_R16_IMM16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_MOV_R16_IMM16, Y_CPU_FORM_GENERIC},
    // 0xC0 - 0xC7
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_RET, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_RET, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_LOAD_SEGMENT_PTR, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_LOAD_SEGMENT_PTR, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_MOV_M8_IMM8, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_MOV_M16_IMM16, Y_CPU_FORM_GENERIC},
    // 0xC8 - 0xCF
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_RETF, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_RETF, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    // 0xD0 - 0xD7
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_CLASSIFY_GROUP_D0},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_CLASSIFY_GROUP_D1},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    // 0xD8 - 0xDF
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    // 0xE0 - 0xE7
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_LOOP, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    // 0xE8 - 0xEF
    {Y_CPU_FORM_CALL_REL16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JMP_REL16, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_JMP_REL8, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    // 0xF0 - 0xF7
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_CLASSIFY_GROUP_F7, Y_CPU_FORM_CLASSIFY_GROUP_F7},
    // 0xF8 - 0xFF
    {Y_CPU_FORM_SET_CLEAR_FLAG, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_SET_CLEAR_FLAG, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_SET_CLEAR_FLAG, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_SET_CLEAR_FLAG, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_SET_CLEAR_FLAG, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_SET_CLEAR_FLAG, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_GENERIC, Y_CPU_FORM_GENERIC},
    {Y_CPU_FORM_CLASSIFY_GROUP_FF, Y_CPU_FORM_GENERIC},
};

Y_MODULE_PRIVATE Y_NOINLINE uint8_t
YCPUClassifyInstructionForm(const YCPUInstruction* instruction, bool is_mod3) {
  const uint8_t form =
      YCPUOpcodeFormTable[instruction->opcode][is_mod3 ? 1 : 0];
  if (form < (uint8_t)Y_CPU_NUM_FORMS) {
    return form;
  }
  switch (form) {
    case Y_CPU_FORM_CLASSIFY_GROUP_80:
      if (instruction->mod_rm.reg == 7) {
        return is_mod3 ? (uint8_t)Y_CPU_FORM_CMP_R8_IMM8
                       : (uint8_t)Y_CPU_FORM_CMP_M8_IMM8;
      }
      return (uint8_t)Y_CPU_FORM_GENERIC;
    case Y_CPU_FORM_CLASSIFY_GROUP_83:
      if (!is_mod3) {
        return instruction->mod_rm.reg == 7 ? (uint8_t)Y_CPU_FORM_CMP_M16_SIMM8
                                            : (uint8_t)Y_CPU_FORM_GENERIC;
      }
      switch (instruction->mod_rm.reg) {
        case 0:
          return (uint8_t)Y_CPU_FORM_ADD_R16_SIMM8;
        case 2:
          return (uint8_t)Y_CPU_FORM_ADC_R16_SIMM8;
        case 3:
          return (uint8_t)Y_CPU_FORM_SBB_R16_SIMM8;
        case 5:
          return (uint8_t)Y_CPU_FORM_SUB_R16_SIMM8;
        case 7:
          return (uint8_t)Y_CPU_FORM_CMP_R16_SIMM8;
        default:
          return (uint8_t)Y_CPU_FORM_GENERIC;
      }
    case Y_CPU_FORM_CLASSIFY_GROUP_D0:
      if (instruction->mod_rm.reg == 4) {
        return (uint8_t)Y_CPU_FORM_SHL_R8_1;
      }
      if (instruction->mod_rm.reg == 5) {
        return (uint8_t)Y_CPU_FORM_SHR_R8_1;
      }
      return (uint8_t)Y_CPU_FORM_GENERIC;
    case Y_CPU_FORM_CLASSIFY_GROUP_D1:
      switch (instruction->mod_rm.reg) {
        case 2:
          return (uint8_t)Y_CPU_FORM_RCL_R16_1;
        case 4:
          return (uint8_t)Y_CPU_FORM_SHL_R16_1;
        case 5:
          return (uint8_t)Y_CPU_FORM_SHR_R16_1;
        default:
          return (uint8_t)Y_CPU_FORM_GENERIC;
      }
    case Y_CPU_FORM_CLASSIFY_GROUP_F7:
      if (!is_mod3) {
        return instruction->mod_rm.reg == 5 ? (uint8_t)Y_CPU_FORM_IMUL_M16
                                            : (uint8_t)Y_CPU_FORM_GENERIC;
      }
      if (instruction->mod_rm.reg == 2) {
        return (uint8_t)Y_CPU_FORM_NOT_R16;
      }
      if (instruction->mod_rm.reg == 4) {
        return (uint8_t)Y_CPU_FORM_MUL_R16;
      }
      return (uint8_t)Y_CPU_FORM_GENERIC;
    case Y_CPU_FORM_CLASSIFY_GROUP_FF:
      if (instruction->mod_rm.reg == 0) {
        return (uint8_t)Y_CPU_FORM_INC_M16;
      }
      if (instruction->mod_rm.reg >= 6) {
        return (uint8_t)Y_CPU_FORM_PUSH_M16;
      }
      return (uint8_t)Y_CPU_FORM_GENERIC;
    case Y_CPU_FORM_CLASSIFY_NON_REP_STOSW:
      return (instruction->prefixes &
              (uint8_t)Y_CPU_PREFIXES_REPETITION_MASK) == 0
                 ? (uint8_t)Y_CPU_FORM_STOSW
                 : (uint8_t)Y_CPU_FORM_GENERIC;
    case Y_CPU_FORM_CLASSIFY_NON_REP_LODSW:
      return (instruction->prefixes &
              (uint8_t)Y_CPU_PREFIXES_REPETITION_MASK) == 0
                 ? (uint8_t)Y_CPU_FORM_LODSW
                 : (uint8_t)Y_CPU_FORM_GENERIC;
    default:
      return (uint8_t)Y_CPU_FORM_GENERIC;
  }
}

// ============================================================================
// Specialised form handlers
// ============================================================================

// Flag bitmasks for unsigned conditional jumps (0x70-0x7B and 0x60-0x6B),
// indexed by (opcode & 0x0F) >> 1.
Y_FILE_PRIVATE const uint16_t YCPUFormJccFlagBitmasks[] = {
    Y_CPU_OF,             // JO / JNO
    Y_CPU_CF,             // JC / JNC
    Y_CPU_ZF,             // JE / JNE
    Y_CPU_CF | Y_CPU_ZF,  // JBE / JNBE
    Y_CPU_SF,             // JS / JNS
    Y_CPU_PF,             // JP / JNP
};

// Generic fallback for instructions without a specialised form.
Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUExecuteGenericForm(YCPUState* cpu, YCPUInstruction* instruction) {
  const YCPUOpcodeMetadata* const metadata =
      &YCPUOpcodeTable[instruction->opcode];
  YCPUInstructionContext context = {
      .cpu = cpu,
      .instruction = instruction,
      .metadata = metadata,
  };
  if (metadata->handler(&context) != Y_CPU_INSTRUCTION_EXECUTED) {
    return Y_CPU_STEP_INVALID;
  }
  if (cpu->has_pending_internal_interrupt || cpu->is_halted ||
      YCPUIsPortInstruction(instruction->opcode) ||
      YCPUGetFlag(cpu, Y_CPU_TF)) {
    return Y_CPU_STEP_STOP_RUN;
  }
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormJccUnsigned(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t cc = instruction->opcode & 0x0Fu;
  const bool flag_set = (cpu->flags & YCPUFormJccFlagBitmasks[cc >> 1]) != 0;
  if (flag_set == ((cc & 1u) == 0)) {
    YCPUAddCycles(cpu, Y_CPU_JUMP_TAKEN_CYCLES);
    cpu->registers[Y_CPU_IP] = YCPUAddSignedOffsetByte(
        cpu->registers[Y_CPU_IP], (uint8_t)instruction->immediate);
  }
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormJccSigned(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t opcode = instruction->opcode;
  const bool is_less = YCPUGetFlag(cpu, Y_CPU_SF) != YCPUGetFlag(cpu, Y_CPU_OF);
  const bool cond =
      (opcode & 2u) != 0 ? (is_less || YCPUGetFlag(cpu, Y_CPU_ZF)) : is_less;
  if (cond == ((opcode & 1u) == 0)) {
    YCPUAddCycles(cpu, Y_CPU_JUMP_TAKEN_CYCLES);
    cpu->registers[Y_CPU_IP] = YCPUAddSignedOffsetByte(
        cpu->registers[Y_CPU_IP], (uint8_t)instruction->immediate);
  }
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormMovR16R16(YCPUState* cpu, YCPUInstruction* instruction) {
  cpu->registers[instruction->mod_rm.reg] =
      cpu->registers[instruction->mod_rm.rm];
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormMovRm16R16(YCPUState* cpu, YCPUInstruction* instruction) {
  cpu->registers[instruction->mod_rm.rm] =
      cpu->registers[instruction->mod_rm.reg];
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormMovR16Imm16(YCPUState* cpu, YCPUInstruction* instruction) {
  cpu->registers[instruction->opcode - 0xB8u] = instruction->immediate;
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormPushR16(YCPUState* cpu, YCPUInstruction* instruction) {
  cpu->registers[Y_CPU_SP] -= 2;
  YCPUWriteToStackTop(cpu, cpu->registers[instruction->opcode - 0x50u]);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormPopR16(YCPUState* cpu, YCPUInstruction* instruction) {
  cpu->registers[instruction->opcode - 0x58u] = YCPUPop(cpu);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormAddR16Simm8(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t rm = instruction->mod_rm.rm;
  const uint32_t op1 = cpu->registers[rm];
  const uint32_t op2 = (uint16_t)(int16_t)(int8_t)instruction->immediate;
  const uint32_t result = op1 + op2;
  cpu->registers[rm] = (uint16_t)result;
  YCPUSetFlagsAfterAdd(cpu, Y_CPU_WORD, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormSubR16Simm8(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t rm = instruction->mod_rm.rm;
  const uint32_t op1 = cpu->registers[rm];
  const uint32_t op2 = (uint16_t)(int16_t)(int8_t)instruction->immediate;
  const uint32_t result = op1 - op2;
  cpu->registers[rm] = (uint16_t)result;
  YCPUSetFlagsAfterSub(cpu, Y_CPU_WORD, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormCmpR16Simm8(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint32_t op1 = cpu->registers[instruction->mod_rm.rm];
  const uint32_t op2 = (uint16_t)(int16_t)(int8_t)instruction->immediate;
  const uint32_t result = op1 - op2;
  YCPUSetFlagsAfterSub(cpu, Y_CPU_WORD, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_ALWAYS_INLINE uint8_t
YCPUFormReadRegisterByte(const YCPUState* cpu, uint8_t reg) {
  return (uint8_t)(cpu->registers[reg & 3u] >> ((reg & 4u) << 1));
}

Y_FILE_PRIVATE Y_ALWAYS_INLINE void YCPUFormWriteRegisterByte(
    YCPUState* cpu, uint8_t reg, uint8_t value) {
  const uint8_t register_index = reg & 3u;
  const uint8_t shift = (uint8_t)((reg & 4u) << 1);
  cpu->registers[register_index] =
      (uint16_t)((cpu->registers[register_index] &
                  (uint16_t)(0xFFu << (8u - shift))) |
                 ((uint16_t)value << shift));
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormTestR8R8(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint32_t op1 = YCPUFormReadRegisterByte(cpu, instruction->mod_rm.rm);
  const uint32_t op2 = YCPUFormReadRegisterByte(cpu, instruction->mod_rm.reg);
  YCPUSetFlagsAfterBoolean(cpu, Y_CPU_BYTE, op1 & op2);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormCallRel16(YCPUState* cpu, YCPUInstruction* instruction) {
  YCPUPushValue(cpu, cpu->registers[Y_CPU_IP]);
  cpu->registers[Y_CPU_IP] =
      YCPUAddSignedOffsetWord(cpu->registers[Y_CPU_IP], instruction->immediate);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormRet(YCPUState* cpu, Y_UNUSED YCPUInstruction* instruction) {
  cpu->registers[Y_CPU_IP] = YCPUPop(cpu);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormLoop(YCPUState* cpu, YCPUInstruction* instruction) {
  if (--cpu->registers[Y_CPU_CX] != 0) {
    YCPUAddCycles(cpu, Y_CPU_JUMP_TAKEN_CYCLES);
    cpu->registers[Y_CPU_IP] = YCPUAddSignedOffsetByte(
        cpu->registers[Y_CPU_IP], (uint8_t)instruction->immediate);
  }
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormJmpRel8(YCPUState* cpu, YCPUInstruction* instruction) {
  cpu->registers[Y_CPU_IP] = YCPUAddSignedOffsetByte(
      cpu->registers[Y_CPU_IP], (uint8_t)instruction->immediate);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormMovAxMoffs(YCPUState* cpu, YCPUInstruction* instruction) {
  YCPUMemoryAddress address;
  address.segment_register_index = Y_CPU_DS;
  YCPUApplySegmentOverride(instruction, &address.segment_register_index);
  address.offset = instruction->immediate;
  cpu->registers[Y_CPU_AX] = YCPUReadMemoryAddressWord(cpu, address);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormMovR16M16(YCPUState* cpu, YCPUInstruction* instruction) {
  cpu->registers[instruction->mod_rm.reg] =
      YCPUReadEffectiveMemoryWord(cpu, instruction);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormMovM16R16(YCPUState* cpu, YCPUInstruction* instruction) {
  YCPUWriteEffectiveMemoryWord(
      cpu, instruction, cpu->registers[instruction->mod_rm.reg]);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormMovR8M8(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t value = YCPUReadEffectiveMemoryByte(cpu, instruction);
  YCPUFormWriteRegisterByte(cpu, instruction->mod_rm.reg, value);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormMovM8R8(YCPUState* cpu, YCPUInstruction* instruction) {
  YCPUWriteEffectiveMemoryByte(
      cpu, instruction, YCPUFormReadRegisterByte(cpu, instruction->mod_rm.reg));
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormMovSregM16(YCPUState* cpu, YCPUInstruction* instruction) {
  cpu->registers[Y_CPU_ES + (instruction->mod_rm.reg & 3u)] =
      YCPUReadEffectiveMemoryWord(cpu, instruction);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormMovM16Imm16(YCPUState* cpu, YCPUInstruction* instruction) {
  YCPUWriteEffectiveMemoryWord(cpu, instruction, instruction->immediate);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormMovM8Imm8(YCPUState* cpu, YCPUInstruction* instruction) {
  YCPUWriteEffectiveMemoryByte(
      cpu, instruction, (uint8_t)instruction->immediate);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormLoadSegmentPtr(YCPUState* cpu, YCPUInstruction* instruction) {
  YCPUMemoryAddress address = YCPUGetMemoryOperandAddress(cpu, instruction);
  const uint16_t offset_value = YCPUReadMemoryAddressWord(cpu, address);
  address.offset = (uint16_t)(address.offset + 2u);
  const uint16_t segment_value = YCPUReadMemoryAddressWord(cpu, address);
  cpu->registers[instruction->mod_rm.reg] = offset_value;
  cpu->registers[instruction->opcode == 0xC4u ? Y_CPU_ES : Y_CPU_DS] =
      segment_value;
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormLea(YCPUState* cpu, YCPUInstruction* instruction) {
  cpu->registers[instruction->mod_rm.reg] =
      YCPUGetMemoryOperandAddress(cpu, instruction).offset;
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormPushSreg(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t reg = (uint8_t)(Y_CPU_ES + ((instruction->opcode >> 3) & 3u));
  YCPUPushValue(cpu, cpu->registers[reg]);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormPopSreg(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t reg = (uint8_t)(Y_CPU_ES + ((instruction->opcode >> 3) & 3u));
  cpu->registers[reg] = YCPUPop(cpu);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormPushM16(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint16_t value = YCPUReadEffectiveMemoryWord(cpu, instruction);
  YCPUPushValue(cpu, value);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormRetf(YCPUState* cpu, Y_UNUSED YCPUInstruction* instruction) {
  cpu->registers[Y_CPU_IP] = YCPUPop(cpu);
  cpu->registers[Y_CPU_CS] = YCPUPop(cpu);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormSubR16M16(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint32_t op2 = YCPUReadEffectiveMemoryWord(cpu, instruction);
  const uint8_t reg = instruction->mod_rm.reg;
  const uint32_t op1 = cpu->registers[reg];
  const uint32_t result = op1 - op2;
  cpu->registers[reg] = (uint16_t)result;
  YCPUSetFlagsAfterSub(cpu, Y_CPU_WORD, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormAddR16M16(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint32_t op2 = YCPUReadEffectiveMemoryWord(cpu, instruction);
  const uint8_t reg = instruction->mod_rm.reg;
  const uint32_t op1 = cpu->registers[reg];
  const uint32_t result = op1 + op2;
  cpu->registers[reg] = (uint16_t)result;
  YCPUSetFlagsAfterAdd(cpu, Y_CPU_WORD, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormCmpR16M16(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint32_t op2 = YCPUReadEffectiveMemoryWord(cpu, instruction);
  const uint32_t op1 = cpu->registers[instruction->mod_rm.reg];
  const uint32_t result = op1 - op2;
  YCPUSetFlagsAfterSub(cpu, Y_CPU_WORD, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormCmpM16R16(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint32_t op1 = YCPUReadEffectiveMemoryWord(cpu, instruction);
  const uint32_t op2 = cpu->registers[instruction->mod_rm.reg];
  const uint32_t result = op1 - op2;
  YCPUSetFlagsAfterSub(cpu, Y_CPU_WORD, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormCmpR8M8(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint32_t op2 = YCPUReadEffectiveMemoryByte(cpu, instruction);
  const uint32_t op1 = YCPUFormReadRegisterByte(cpu, instruction->mod_rm.reg);
  const uint32_t result = op1 - op2;
  YCPUSetFlagsAfterSub(cpu, Y_CPU_BYTE, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormCmpM8R8(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint32_t op1 = YCPUReadEffectiveMemoryByte(cpu, instruction);
  const uint32_t op2 = YCPUFormReadRegisterByte(cpu, instruction->mod_rm.reg);
  const uint32_t result = op1 - op2;
  YCPUSetFlagsAfterSub(cpu, Y_CPU_BYTE, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormCmpM16Simm8(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint32_t op1 = YCPUReadEffectiveMemoryWord(cpu, instruction);
  const uint32_t op2 = (uint16_t)(int16_t)(int8_t)instruction->immediate;
  const uint32_t result = op1 - op2;
  YCPUSetFlagsAfterSub(cpu, Y_CPU_WORD, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormCmpM8Imm8(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint32_t op1 = YCPUReadEffectiveMemoryByte(cpu, instruction);
  const uint32_t op2 = (uint8_t)instruction->immediate;
  const uint32_t result = op1 - op2;
  YCPUSetFlagsAfterSub(cpu, Y_CPU_BYTE, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormIncM16(YCPUState* cpu, YCPUInstruction* instruction) {
  const YCPUMemoryAddress address =
      YCPUGetMemoryOperandAddress(cpu, instruction);
  const uint32_t op1 = YCPUReadMemoryAddressWord(cpu, address);
  const uint32_t result = op1 + 1u;
  YCPUWriteMemoryAddressWord(cpu, address, (uint16_t)result);
  YCPUSetFlagsAfterInc(cpu, Y_CPU_WORD, op1, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormLodsw(YCPUState* cpu, YCPUInstruction* instruction) {
  YCPUMemoryAddress address;
  address.segment_register_index = Y_CPU_DS;
  YCPUApplySegmentOverride(instruction, &address.segment_register_index);
  address.offset = cpu->registers[Y_CPU_SI];
  cpu->registers[Y_CPU_AX] = YCPUReadMemoryAddressWord(cpu, address);
  if (YCPUGetFlag(cpu, Y_CPU_DF)) {
    cpu->registers[Y_CPU_SI] -= 2;
  } else {
    cpu->registers[Y_CPU_SI] += 2;
  }
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormStosw(YCPUState* cpu, Y_UNUSED YCPUInstruction* instruction) {
  YCPUMemoryAddress address;
  address.segment_register_index = Y_CPU_ES;
  address.offset = cpu->registers[Y_CPU_DI];
  YCPUWriteMemoryAddressWord(cpu, address, cpu->registers[Y_CPU_AX]);
  if (YCPUGetFlag(cpu, Y_CPU_DF)) {
    cpu->registers[Y_CPU_DI] -= 2;
  } else {
    cpu->registers[Y_CPU_DI] += 2;
  }
  return Y_CPU_STEP_CONTINUE;
}

// Flag bitmasks for CLC/STC (0xF8-0xF9), CLI/STI (0xFA-0xFB), and
// CLD/STD (0xFC-0xFD), indexed by (opcode - 0xF8) >> 1.
Y_FILE_PRIVATE const uint16_t YCPUFormClearSetFlagBitmasks[] = {
    Y_CPU_CF,
    Y_CPU_IF,
    Y_CPU_DF,
};

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormAddR16R16(YCPUState* cpu, YCPUInstruction* instruction) {
  const bool reg_is_dest = (instruction->opcode & 2u) != 0;
  const uint8_t dest_index =
      reg_is_dest ? instruction->mod_rm.reg : instruction->mod_rm.rm;
  const uint8_t source_index =
      reg_is_dest ? instruction->mod_rm.rm : instruction->mod_rm.reg;
  const uint32_t op1 = cpu->registers[dest_index];
  const uint32_t op2 = cpu->registers[source_index];
  const uint32_t result = op1 + op2;
  cpu->registers[dest_index] = (uint16_t)result;
  YCPUSetFlagsAfterAdd(cpu, Y_CPU_WORD, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormSubR16R16(YCPUState* cpu, YCPUInstruction* instruction) {
  const bool reg_is_dest = (instruction->opcode & 2u) != 0;
  const uint8_t dest_index =
      reg_is_dest ? instruction->mod_rm.reg : instruction->mod_rm.rm;
  const uint8_t source_index =
      reg_is_dest ? instruction->mod_rm.rm : instruction->mod_rm.reg;
  const uint32_t op1 = cpu->registers[dest_index];
  const uint32_t op2 = cpu->registers[source_index];
  const uint32_t result = op1 - op2;
  cpu->registers[dest_index] = (uint16_t)result;
  YCPUSetFlagsAfterSub(cpu, Y_CPU_WORD, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormCmpR16R16(YCPUState* cpu, YCPUInstruction* instruction) {
  const bool reg_is_dest = (instruction->opcode & 2u) != 0;
  const uint8_t dest_index =
      reg_is_dest ? instruction->mod_rm.reg : instruction->mod_rm.rm;
  const uint8_t source_index =
      reg_is_dest ? instruction->mod_rm.rm : instruction->mod_rm.reg;
  const uint32_t op1 = cpu->registers[dest_index];
  const uint32_t op2 = cpu->registers[source_index];
  YCPUSetFlagsAfterSub(cpu, Y_CPU_WORD, op1, op2, op1 - op2);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormOrR16R16(YCPUState* cpu, YCPUInstruction* instruction) {
  const bool reg_is_dest = (instruction->opcode & 2u) != 0;
  const uint8_t dest_index =
      reg_is_dest ? instruction->mod_rm.reg : instruction->mod_rm.rm;
  const uint8_t source_index =
      reg_is_dest ? instruction->mod_rm.rm : instruction->mod_rm.reg;
  const uint32_t result =
      (uint32_t)cpu->registers[dest_index] | cpu->registers[source_index];
  cpu->registers[dest_index] = (uint16_t)result;
  YCPUSetFlagsAfterBoolean(cpu, Y_CPU_WORD, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormXorR16R16(YCPUState* cpu, YCPUInstruction* instruction) {
  const bool reg_is_dest = (instruction->opcode & 2u) != 0;
  const uint8_t dest_index =
      reg_is_dest ? instruction->mod_rm.reg : instruction->mod_rm.rm;
  const uint8_t source_index =
      reg_is_dest ? instruction->mod_rm.rm : instruction->mod_rm.reg;
  const uint32_t result =
      (uint32_t)cpu->registers[dest_index] ^ cpu->registers[source_index];
  cpu->registers[dest_index] = (uint16_t)result;
  YCPUSetFlagsAfterBoolean(cpu, Y_CPU_WORD, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormAddR8R8(YCPUState* cpu, YCPUInstruction* instruction) {
  const bool reg_is_dest = (instruction->opcode & 2u) != 0;
  const uint8_t dest_index =
      reg_is_dest ? instruction->mod_rm.reg : instruction->mod_rm.rm;
  const uint8_t source_index =
      reg_is_dest ? instruction->mod_rm.rm : instruction->mod_rm.reg;
  const uint32_t op1 = YCPUFormReadRegisterByte(cpu, dest_index);
  const uint32_t op2 = YCPUFormReadRegisterByte(cpu, source_index);
  const uint32_t result = op1 + op2;
  YCPUFormWriteRegisterByte(cpu, dest_index, (uint8_t)result);
  YCPUSetFlagsAfterAdd(cpu, Y_CPU_BYTE, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormXorR8R8(YCPUState* cpu, YCPUInstruction* instruction) {
  const bool reg_is_dest = (instruction->opcode & 2u) != 0;
  const uint8_t dest_index =
      reg_is_dest ? instruction->mod_rm.reg : instruction->mod_rm.rm;
  const uint8_t source_index =
      reg_is_dest ? instruction->mod_rm.rm : instruction->mod_rm.reg;
  const uint32_t result = (uint32_t)YCPUFormReadRegisterByte(cpu, dest_index) ^
                          YCPUFormReadRegisterByte(cpu, source_index);
  YCPUFormWriteRegisterByte(cpu, dest_index, (uint8_t)result);
  YCPUSetFlagsAfterBoolean(cpu, Y_CPU_BYTE, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormMovR8R8(YCPUState* cpu, YCPUInstruction* instruction) {
  const bool reg_is_dest = (instruction->opcode & 2u) != 0;
  const uint8_t dest_index =
      reg_is_dest ? instruction->mod_rm.reg : instruction->mod_rm.rm;
  const uint8_t source_index =
      reg_is_dest ? instruction->mod_rm.rm : instruction->mod_rm.reg;
  YCPUFormWriteRegisterByte(
      cpu, dest_index, YCPUFormReadRegisterByte(cpu, source_index));
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormMovR8Imm8(YCPUState* cpu, YCPUInstruction* instruction) {
  YCPUFormWriteRegisterByte(
      cpu, (uint8_t)(instruction->opcode - 0xB0u),
      (uint8_t)instruction->immediate);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormMovSregR16(YCPUState* cpu, YCPUInstruction* instruction) {
  cpu->registers[Y_CPU_ES + (instruction->mod_rm.reg & 3u)] =
      cpu->registers[instruction->mod_rm.rm];
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormMovR16Sreg(YCPUState* cpu, YCPUInstruction* instruction) {
  cpu->registers[instruction->mod_rm.rm] =
      cpu->registers[Y_CPU_ES + (instruction->mod_rm.reg & 3u)];
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormCmpAlImm8(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint32_t op1 = cpu->registers[Y_CPU_AX] & 0xFFu;
  const uint32_t op2 = instruction->immediate & 0xFFu;
  YCPUSetFlagsAfterSub(cpu, Y_CPU_BYTE, op1, op2, op1 - op2);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormCmpAxImm16(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint32_t op1 = cpu->registers[Y_CPU_AX];
  const uint32_t op2 = instruction->immediate;
  YCPUSetFlagsAfterSub(cpu, Y_CPU_WORD, op1, op2, op1 - op2);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormAddAxImm16(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint32_t op1 = cpu->registers[Y_CPU_AX];
  const uint32_t op2 = instruction->immediate;
  const uint32_t result = op1 + op2;
  cpu->registers[Y_CPU_AX] = (uint16_t)result;
  YCPUSetFlagsAfterAdd(cpu, Y_CPU_WORD, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormAdcR16Simm8(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t register_index = instruction->mod_rm.rm;
  const uint32_t op1 = cpu->registers[register_index];
  const uint32_t op2 = (uint16_t)(int16_t)(int8_t)instruction->immediate;
  const uint32_t carry = (uint32_t)YCPUGetFlag(cpu, Y_CPU_CF);
  const uint32_t result = op1 + op2 + carry;
  cpu->registers[register_index] = (uint16_t)result;
  YCPUSetFlagsAfterAdd(cpu, Y_CPU_WORD, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormSbbR16Simm8(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t register_index = instruction->mod_rm.rm;
  const uint32_t op1 = cpu->registers[register_index];
  const uint32_t op2 = (uint16_t)(int16_t)(int8_t)instruction->immediate;
  const uint32_t borrow = (uint32_t)YCPUGetFlag(cpu, Y_CPU_CF);
  const uint32_t result = op1 - op2 - borrow;
  cpu->registers[register_index] = (uint16_t)result;
  YCPUSetFlagsAfterSub(cpu, Y_CPU_WORD, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormIncR16(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t register_index = (uint8_t)(instruction->opcode - 0x40u);
  const uint32_t op1 = cpu->registers[register_index];
  const uint32_t result = op1 + 1u;
  cpu->registers[register_index] = (uint16_t)result;
  YCPUSetFlagsAfterInc(cpu, Y_CPU_WORD, op1, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormDecR16(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t register_index = (uint8_t)(instruction->opcode - 0x48u);
  const uint32_t op1 = cpu->registers[register_index];
  const uint32_t result = op1 - 1u;
  cpu->registers[register_index] = (uint16_t)result;
  YCPUSetFlagsAfterDec(cpu, Y_CPU_WORD, op1, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormCbw(YCPUState* cpu, Y_UNUSED YCPUInstruction* instruction) {
  cpu->registers[Y_CPU_AX] =
      (uint16_t)(int16_t)(int8_t)(cpu->registers[Y_CPU_AX] & 0xFFu);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormSetClearFlag(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t opcode_index = (uint8_t)(instruction->opcode - 0xF8u);
  YCPUSetFlag(
      cpu, (YCPUFlag)YCPUFormClearSetFlagBitmasks[opcode_index >> 1],
      (opcode_index & 1u) != 0);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormShlR16By1(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t register_index = instruction->mod_rm.rm;
  const uint32_t value = cpu->registers[register_index];
  const uint32_t result = (value << 1) & 0xFFFFu;
  cpu->registers[register_index] = (uint16_t)result;
  const bool carry = (value & 0x8000u) != 0;
  const bool overflow = carry != ((result & 0x8000u) != 0);
  YCPUSetFlagsAfterShift(cpu, Y_CPU_WORD, result, carry, overflow);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormShrR8By1(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t register_index = instruction->mod_rm.rm;
  const uint32_t value = YCPUFormReadRegisterByte(cpu, register_index);
  const uint32_t result = value >> 1;
  YCPUFormWriteRegisterByte(cpu, register_index, (uint8_t)result);
  const bool carry = (value & 1u) != 0;
  const bool overflow = (value & 0x80u) != 0;
  YCPUSetFlagsAfterShift(cpu, Y_CPU_BYTE, result, carry, overflow);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormAdcR16R16(YCPUState* cpu, YCPUInstruction* instruction) {
  const bool reg_is_dest = (instruction->opcode & 2u) != 0;
  const uint8_t dest_index =
      reg_is_dest ? instruction->mod_rm.reg : instruction->mod_rm.rm;
  const uint8_t source_index =
      reg_is_dest ? instruction->mod_rm.rm : instruction->mod_rm.reg;
  const uint32_t op1 = cpu->registers[dest_index];
  const uint32_t op2 = cpu->registers[source_index];
  const uint32_t carry = (uint32_t)YCPUGetFlag(cpu, Y_CPU_CF);
  const uint32_t result = op1 + op2 + carry;
  cpu->registers[dest_index] = (uint16_t)result;
  YCPUSetFlagsAfterAdd(cpu, Y_CPU_WORD, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormSbbR16R16(YCPUState* cpu, YCPUInstruction* instruction) {
  const bool reg_is_dest = (instruction->opcode & 2u) != 0;
  const uint8_t dest_index =
      reg_is_dest ? instruction->mod_rm.reg : instruction->mod_rm.rm;
  const uint8_t source_index =
      reg_is_dest ? instruction->mod_rm.rm : instruction->mod_rm.reg;
  const uint32_t op1 = cpu->registers[dest_index];
  const uint32_t op2 = cpu->registers[source_index];
  const uint32_t borrow = (uint32_t)YCPUGetFlag(cpu, Y_CPU_CF);
  const uint32_t result = op1 - op2 - borrow;
  cpu->registers[dest_index] = (uint16_t)result;
  YCPUSetFlagsAfterSub(cpu, Y_CPU_WORD, op1, op2, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormTestAlImm8(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint32_t result =
      (cpu->registers[Y_CPU_AX] & 0xFFu) & (instruction->immediate & 0xFFu);
  YCPUSetFlagsAfterBoolean(cpu, Y_CPU_BYTE, result);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormCmpR8Imm8(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint32_t op1 = YCPUFormReadRegisterByte(cpu, instruction->mod_rm.rm);
  const uint32_t op2 = instruction->immediate & 0xFFu;
  YCPUSetFlagsAfterSub(cpu, Y_CPU_BYTE, op1, op2, op1 - op2);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormXchgAxR16(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t register_index = (uint8_t)(instruction->opcode - 0x90u);
  const uint16_t temp = cpu->registers[Y_CPU_AX];
  cpu->registers[Y_CPU_AX] = cpu->registers[register_index];
  cpu->registers[register_index] = temp;
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormXchgR8R8(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t reg_index = instruction->mod_rm.reg;
  const uint8_t rm_index = instruction->mod_rm.rm;
  const uint8_t reg_value = YCPUFormReadRegisterByte(cpu, reg_index);
  const uint8_t rm_value = YCPUFormReadRegisterByte(cpu, rm_index);
  YCPUFormWriteRegisterByte(cpu, rm_index, reg_value);
  YCPUFormWriteRegisterByte(cpu, reg_index, rm_value);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormPushf(YCPUState* cpu, Y_UNUSED YCPUInstruction* instruction) {
  YCPUPushValue(cpu, cpu->flags);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormPopf(YCPUState* cpu, Y_UNUSED YCPUInstruction* instruction) {
  cpu->flags = YCPUToFlagsRegisterValue(YCPUPop(cpu));
  return YCPUGetFlag(cpu, Y_CPU_TF) ? Y_CPU_STEP_STOP_RUN : Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormCallFar(YCPUState* cpu, YCPUInstruction* instruction) {
  YCPUPushValue(cpu, cpu->registers[Y_CPU_CS]);
  YCPUPushValue(cpu, cpu->registers[Y_CPU_IP]);
  cpu->registers[Y_CPU_CS] = instruction->displacement;
  cpu->registers[Y_CPU_IP] = instruction->immediate;
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormJmpRel16(YCPUState* cpu, YCPUInstruction* instruction) {
  cpu->registers[Y_CPU_IP] =
      YCPUAddSignedOffsetWord(cpu->registers[Y_CPU_IP], instruction->immediate);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormShrR16By1(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t register_index = instruction->mod_rm.rm;
  const uint32_t value = cpu->registers[register_index];
  const uint32_t result = value >> 1;
  cpu->registers[register_index] = (uint16_t)result;
  const bool carry = (value & 1u) != 0;
  const bool overflow = (value & 0x8000u) != 0;
  YCPUSetFlagsAfterShift(cpu, Y_CPU_WORD, result, carry, overflow);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormRclR16By1(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t register_index = instruction->mod_rm.rm;
  const uint32_t value = cpu->registers[register_index];
  const uint32_t old_carry = (uint32_t)YCPUGetFlag(cpu, Y_CPU_CF);
  const uint32_t result = ((value << 1) | old_carry) & 0xFFFFu;
  cpu->registers[register_index] = (uint16_t)result;
  const bool carry = (value & 0x8000u) != 0;
  const bool overflow = carry != ((result & 0x8000u) != 0);
  YCPUSetCarryAndOverflowFlags(cpu, carry, overflow);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormShlR8By1(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t register_index = instruction->mod_rm.rm;
  const uint32_t value = YCPUFormReadRegisterByte(cpu, register_index);
  const uint32_t result = (value << 1) & 0xFFu;
  YCPUFormWriteRegisterByte(cpu, register_index, (uint8_t)result);
  const bool carry = (value & 0x80u) != 0;
  const bool overflow = carry != ((result & 0x80u) != 0);
  YCPUSetFlagsAfterShift(cpu, Y_CPU_BYTE, result, carry, overflow);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormNotR16(YCPUState* cpu, YCPUInstruction* instruction) {
  const uint8_t register_index = instruction->mod_rm.rm;
  cpu->registers[register_index] = (uint16_t)(~cpu->registers[register_index]);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormMulR16(YCPUState* cpu, YCPUInstruction* instruction) {
  YCPUAddCycles(cpu, Y_CPU_MUL_WORD_CYCLES);
  const uint32_t result = (uint32_t)cpu->registers[Y_CPU_AX] *
                          cpu->registers[instruction->mod_rm.rm];
  cpu->registers[Y_CPU_AX] = (uint16_t)result;
  cpu->registers[Y_CPU_DX] = (uint16_t)(result >> 16);
  const bool did_overflow = result > 0xFFFFu;
  YCPUSetCarryAndOverflowFlags(cpu, did_overflow, did_overflow);
  return Y_CPU_STEP_CONTINUE;
}

Y_FILE_PRIVATE Y_HOT YCPUStepResult
YCPUFormImulM16(YCPUState* cpu, YCPUInstruction* instruction) {
  YCPUAddCycles(cpu, Y_CPU_IMUL_WORD_CYCLES);
  const int32_t op1 = (int16_t)cpu->registers[Y_CPU_AX];
  const int32_t op2 = (int16_t)YCPUReadEffectiveMemoryWord(cpu, instruction);
  const int32_t result = op1 * op2;
  cpu->registers[Y_CPU_AX] = (uint16_t)result;
  cpu->registers[Y_CPU_DX] = (uint16_t)((uint32_t)result >> 16);
  const bool did_overflow = result > YCPUMaxSignedValue[Y_CPU_WORD] ||
                            result < YCPUMinSignedValue[Y_CPU_WORD];
  YCPUSetCarryAndOverflowFlags(cpu, did_overflow, did_overflow);
  return Y_CPU_STEP_CONTINUE;
}

Y_MODULE_PRIVATE const YCPUFormHandler YCPUFormHandlers[Y_CPU_NUM_FORMS] = {
    YCPUExecuteGenericForm,  // Y_CPU_FORM_GENERIC
    YCPUFormJccUnsigned,     // Y_CPU_FORM_JCC_UNSIGNED
    YCPUFormJccSigned,       // Y_CPU_FORM_JCC_SIGNED
    YCPUFormMovR16R16,       // Y_CPU_FORM_MOV_R16_R16
    YCPUFormMovRm16R16,      // Y_CPU_FORM_MOV_RM16_R16
    YCPUFormMovR16Imm16,     // Y_CPU_FORM_MOV_R16_IMM16
    YCPUFormPushR16,         // Y_CPU_FORM_PUSH_R16
    YCPUFormPopR16,          // Y_CPU_FORM_POP_R16
    YCPUFormAddR16Simm8,     // Y_CPU_FORM_ADD_R16_SIMM8
    YCPUFormSubR16Simm8,     // Y_CPU_FORM_SUB_R16_SIMM8
    YCPUFormCmpR16Simm8,     // Y_CPU_FORM_CMP_R16_SIMM8
    YCPUFormTestR8R8,        // Y_CPU_FORM_TEST_R8_R8
    YCPUFormCallRel16,       // Y_CPU_FORM_CALL_REL16
    YCPUFormRet,             // Y_CPU_FORM_RET
    YCPUFormLoop,            // Y_CPU_FORM_LOOP
    YCPUFormJmpRel8,         // Y_CPU_FORM_JMP_REL8
    YCPUFormMovAxMoffs,      // Y_CPU_FORM_MOV_AX_MOFFS
    YCPUFormMovR16M16,       // Y_CPU_FORM_MOV_R16_M16
    YCPUFormMovM16R16,       // Y_CPU_FORM_MOV_M16_R16
    YCPUFormMovR8M8,         // Y_CPU_FORM_MOV_R8_M8
    YCPUFormMovM8R8,         // Y_CPU_FORM_MOV_M8_R8
    YCPUFormMovSregM16,      // Y_CPU_FORM_MOV_SREG_M16
    YCPUFormMovM16Imm16,     // Y_CPU_FORM_MOV_M16_IMM16
    YCPUFormMovM8Imm8,       // Y_CPU_FORM_MOV_M8_IMM8
    YCPUFormLoadSegmentPtr,  // Y_CPU_FORM_LOAD_SEGMENT_PTR
    YCPUFormLea,             // Y_CPU_FORM_LEA
    YCPUFormPushSreg,        // Y_CPU_FORM_PUSH_SREG
    YCPUFormPopSreg,         // Y_CPU_FORM_POP_SREG
    YCPUFormPushM16,         // Y_CPU_FORM_PUSH_M16
    YCPUFormRetf,            // Y_CPU_FORM_RETF
    YCPUFormSubR16M16,       // Y_CPU_FORM_SUB_R16_M16
    YCPUFormAddR16M16,       // Y_CPU_FORM_ADD_R16_M16
    YCPUFormCmpR16M16,       // Y_CPU_FORM_CMP_R16_M16
    YCPUFormCmpM16R16,       // Y_CPU_FORM_CMP_M16_R16
    YCPUFormCmpR8M8,         // Y_CPU_FORM_CMP_R8_M8
    YCPUFormCmpM8R8,         // Y_CPU_FORM_CMP_M8_R8
    YCPUFormCmpM16Simm8,     // Y_CPU_FORM_CMP_M16_SIMM8
    YCPUFormCmpM8Imm8,       // Y_CPU_FORM_CMP_M8_IMM8
    YCPUFormIncM16,          // Y_CPU_FORM_INC_M16
    YCPUFormLodsw,           // Y_CPU_FORM_LODSW
    YCPUFormStosw,           // Y_CPU_FORM_STOSW
    YCPUFormAddR16R16,       // Y_CPU_FORM_ADD_R16_R16
    YCPUFormSubR16R16,       // Y_CPU_FORM_SUB_R16_R16
    YCPUFormCmpR16R16,       // Y_CPU_FORM_CMP_R16_R16
    YCPUFormOrR16R16,        // Y_CPU_FORM_OR_R16_R16
    YCPUFormXorR16R16,       // Y_CPU_FORM_XOR_R16_R16
    YCPUFormAddR8R8,         // Y_CPU_FORM_ADD_R8_R8
    YCPUFormXorR8R8,         // Y_CPU_FORM_XOR_R8_R8
    YCPUFormMovR8R8,         // Y_CPU_FORM_MOV_R8_R8
    YCPUFormMovR8Imm8,       // Y_CPU_FORM_MOV_R8_IMM8
    YCPUFormMovSregR16,      // Y_CPU_FORM_MOV_SREG_R16
    YCPUFormMovR16Sreg,      // Y_CPU_FORM_MOV_R16_SREG
    YCPUFormCmpAlImm8,       // Y_CPU_FORM_CMP_AL_IMM8
    YCPUFormCmpAxImm16,      // Y_CPU_FORM_CMP_AX_IMM16
    YCPUFormAddAxImm16,      // Y_CPU_FORM_ADD_AX_IMM16
    YCPUFormAdcR16Simm8,     // Y_CPU_FORM_ADC_R16_SIMM8
    YCPUFormSbbR16Simm8,     // Y_CPU_FORM_SBB_R16_SIMM8
    YCPUFormIncR16,          // Y_CPU_FORM_INC_R16
    YCPUFormDecR16,          // Y_CPU_FORM_DEC_R16
    YCPUFormCbw,             // Y_CPU_FORM_CBW
    YCPUFormSetClearFlag,    // Y_CPU_FORM_SET_CLEAR_FLAG
    YCPUFormShlR16By1,       // Y_CPU_FORM_SHL_R16_1
    YCPUFormShrR8By1,        // Y_CPU_FORM_SHR_R8_1
    YCPUFormAdcR16R16,       // Y_CPU_FORM_ADC_R16_R16
    YCPUFormSbbR16R16,       // Y_CPU_FORM_SBB_R16_R16
    YCPUFormTestAlImm8,      // Y_CPU_FORM_TEST_AL_IMM8
    YCPUFormCmpR8Imm8,       // Y_CPU_FORM_CMP_R8_IMM8
    YCPUFormXchgAxR16,       // Y_CPU_FORM_XCHG_AX_R16
    YCPUFormXchgR8R8,        // Y_CPU_FORM_XCHG_R8_R8
    YCPUFormPushf,           // Y_CPU_FORM_PUSHF
    YCPUFormPopf,            // Y_CPU_FORM_POPF
    YCPUFormCallFar,         // Y_CPU_FORM_CALL_FAR
    YCPUFormJmpRel16,        // Y_CPU_FORM_JMP_REL16
    YCPUFormShrR16By1,       // Y_CPU_FORM_SHR_R16_1
    YCPUFormRclR16By1,       // Y_CPU_FORM_RCL_R16_1
    YCPUFormShlR8By1,        // Y_CPU_FORM_SHL_R8_1
    YCPUFormNotR16,          // Y_CPU_FORM_NOT_R16
    YCPUFormMulR16,          // Y_CPU_FORM_MUL_R16
    YCPUFormImulM16,         // Y_CPU_FORM_IMUL_M16
};
