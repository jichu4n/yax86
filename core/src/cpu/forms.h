#ifndef YAX86_CPU_FORMS_H
#define YAX86_CPU_FORMS_H

#ifndef YAX86_IMPLEMENTATION
#include "../util/common.h"
#include "public.h"
#include "types.h"
#endif  // YAX86_IMPLEMENTATION

enum {
  // IN and OUT are two families of four - 0xE4-0xE7 takes the port number as
  // an immediate, 0xEC-0xEF takes it in DX - differing only in bit 3. Leaving
  // that bit free along with the two that select direction and width matches
  // both families and nothing else.
  Y_CPU_PORT_INSTRUCTION_MASK = 0xF4,
  Y_CPU_PORT_INSTRUCTION_VALUE = 0xE4,
};

// Whether an opcode reads or writes an I/O port.
Y_MODULE_PRIVATE_HEADER inline bool YCPUIsPortInstruction(uint8_t opcode) {
  return (opcode & Y_CPU_PORT_INSTRUCTION_MASK) == Y_CPU_PORT_INSTRUCTION_VALUE;
}

// Outcome of executing one decoded instruction through the YCPUFormHandlers[]
// dispatch in YCPUTick(). Except for YCPUFormPopf() (which stops a run when
// POPF sets TF), specialised forms cannot fail or trigger any mid-run stop
// condition and return Y_CPU_STEP_CONTINUE unconditionally, so YCPUTick() tests
// one status value instead of re-checking interrupt/halt/TF/port flags per
// instruction.
typedef enum YCPUStepResult {
  Y_CPU_STEP_CONTINUE = 0,
  Y_CPU_STEP_STOP_RUN = 1,
  Y_CPU_STEP_INVALID = 2,
} YCPUStepResult;

typedef YCPUStepResult (*YCPUFormHandler)(
    YCPUState* cpu, YCPUInstruction* instruction);

// Classifies a decoded instruction into its YCPUInstructionForm index into
// YCPUFormHandlers[].
Y_MODULE_PRIVATE uint8_t
YCPUClassifyInstructionForm(const YCPUInstruction* instruction, bool is_mod3);

// Dispatch table mapping YCPUInstructionForm to its specialised handler.
#ifndef YAX86_IMPLEMENTATION
extern const YCPUFormHandler YCPUFormHandlers[Y_CPU_NUM_FORMS];
#endif  // YAX86_IMPLEMENTATION

#endif  // YAX86_CPU_FORMS_H
