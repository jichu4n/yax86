#ifndef YAX86_IMPLEMENTATION
#include "../util/common.h"
#include "cycles.h"
#include "instructions.h"
#include "operands.h"
#include "public.h"
#include "types.h"
#endif  // YAX86_IMPLEMENTATION

#define Y_CPU_ERROR(...) \
  Y_LOG(cpu->config.logger, &YCPULogModule, Y_LOG_LEVEL_ERROR, __VA_ARGS__)
#define Y_CPU_WARN(...) \
  Y_LOG(cpu->config.logger, &YCPULogModule, Y_LOG_LEVEL_WARN, __VA_ARGS__)
#define Y_CPU_INFO(...) \
  Y_LOG(cpu->config.logger, &YCPULogModule, Y_LOG_LEVEL_INFO, __VA_ARGS__)
#define Y_CPU_DEBUG(...) \
  Y_LOG(cpu->config.logger, &YCPULogModule, Y_LOG_LEVEL_DEBUG, __VA_ARGS__)

// ============================================================================
// CPU state
// ============================================================================

Y_PUBLIC void YCPUInit(YCPUState* cpu) {
  cpu->flags = Y_CPU_INITIAL_FLAGS;

  // The only place the counts are read, so a host gets told here or not at all.
  const uint32_t num_entries = cpu->config.decode_cache_num_entries;
  const uint32_t num_index_entries = cpu->config.decode_cache_index_num_entries;
  if (cpu->config.decode_cache == NULL) {
    return;
  }
  if (cpu->config.decode_cache_index == NULL ||
      num_entries < Y_CPU_DECODE_CACHE_MIN_ENTRIES ||
      num_entries > Y_CPU_DECODE_CACHE_MAX_ENTRIES ||
      num_index_entries < Y_CPU_DECODE_CACHE_INDEX_MIN_ENTRIES ||
      num_index_entries > Y_CPU_DECODE_CACHE_INDEX_MAX_ENTRIES ||
      (num_index_entries & (num_index_entries - 1)) != 0) {
    // The CPU runs without a cache.
    Y_CPU_ERROR(
        "decode_cache_invalid_config", Y_LOG_UINT("entries", num_entries),
        Y_LOG_UINT("index_entries", num_index_entries),
        Y_LOG_BOOL("has_index", cpu->config.decode_cache_index != NULL));
    // The CPU's own copy, so a rejected cache is simply not there.
    cpu->config.decode_cache = NULL;
    cpu->config.decode_cache_index = NULL;
    return;
  }

  const uint32_t num_sets = num_index_entries / Y_CPU_DECODE_CACHE_INDEX_WAYS;

  cpu->decode_cache = cpu->config.decode_cache;
  cpu->decode_cache_index = cpu->config.decode_cache_index;
  cpu->decode_cache_num_entries = (uint16_t)num_entries;
  cpu->decode_cache_head = 0;
  cpu->decode_cache_index_set_mask =
      (uint16_t)((num_sets - 1) * Y_CPU_DECODE_CACHE_INDEX_WAYS *
                 sizeof(uint16_t));

  uint16_t* const index = cpu->decode_cache_index;
  for (uint32_t i = 0; i < num_index_entries; ++i) {
    index[i] = Y_CPU_DECODE_CACHE_EMPTY_INDEX;
  }
}

// ============================================================================
// Instruction decoding
// ============================================================================

// The two prefix groups are each a contiguous encoding family, so a masked
// compare identifies a whole group and the bits the mask leaves free say which
// member it is.
enum {
  // Segment overrides encode as 001ss110, where ss selects the segment.
  Y_CPU_SEGMENT_OVERRIDE_PREFIX_MASK = 0xE7,
  Y_CPU_SEGMENT_OVERRIDE_PREFIX_VALUE = 0x26,
  // Position of the ss field within a segment override prefix.
  Y_CPU_SEGMENT_OVERRIDE_PREFIX_SHIFT = 3,
  Y_CPU_SEGMENT_OVERRIDE_PREFIX_SEGMENT_MASK = 0x03,

  // Within the LOCK and repetition prefix group, bit 1 separates the
  // repetition prefixes (REPNZ, REP) from LOCK and its undocumented 0xF1
  // alias.
  Y_CPU_REPETITION_PREFIX_BIT = 0x02,
};

// Whether a byte is a segment override prefix. The mask pins every bit but the
// two that select the segment, so it matches those four bytes and nothing else.
Y_FILE_PRIVATE inline bool YCPUIsSegmentOverridePrefix(uint8_t byte) {
  return (byte & Y_CPU_SEGMENT_OVERRIDE_PREFIX_MASK) ==
         Y_CPU_SEGMENT_OVERRIDE_PREFIX_VALUE;
}

// Whether a byte is a LOCK or repetition prefix. These four are consecutive,
// so this is a range check rather than a mask - which is both clearer and one
// instruction cheaper, since a compiler folds it into a single subtract and
// compare.
Y_FILE_PRIVATE inline bool YCPUIsLockOrRepetitionPrefix(uint8_t byte) {
  return byte >= Y_CPU_PREFIX_LOCK && byte <= Y_CPU_PREFIX_REP;
}

// Record what a prefix byte selects, and report whether it was a prefix at
// all. Deciding which group a byte belongs to is the same test as deciding
// whether it is a prefix, so both happen here rather than the caller asking
// first and this asking again.
//
// The cheaper test goes first. A byte that is not a prefix runs both, and that
// is the common case by far - every instruction ends the loop with one.
Y_FILE_PRIVATE bool YCPUApplyPrefixByte(
    YCPUInstruction* instruction, uint8_t byte) {
  if (YCPUIsLockOrRepetitionPrefix(byte)) {
    // LOCK and its 0xF1 alias advance IP, but nothing acts on them, so only a
    // repetition prefix is worth recording.
    if (byte & Y_CPU_REPETITION_PREFIX_BIT) {
      instruction->prefixes =
          (uint8_t)((instruction->prefixes &
                     (uint8_t)Y_CPU_PREFIXES_SEGMENT_MASK) |
                    (byte & (uint8_t)Y_CPU_PREFIXES_REPETITION_MASK));
    }
    return true;
  }
  if (YCPUIsSegmentOverridePrefix(byte)) {
    // The segment field is in the 8086's sreg encoding order, which is the
    // order Y_CPU_ES through Y_CPU_DS are numbered in, so the register index is
    // an offset from Y_CPU_ES.
    const uint8_t segment =
        (uint8_t)(Y_CPU_ES + ((byte >> Y_CPU_SEGMENT_OVERRIDE_PREFIX_SHIFT) &
                              Y_CPU_SEGMENT_OVERRIDE_PREFIX_SEGMENT_MASK));
    instruction->prefixes =
        (uint8_t)((instruction->prefixes &
                   (uint8_t)Y_CPU_PREFIXES_REPETITION_MASK) |
                  (uint8_t)(segment << Y_CPU_PREFIXES_SEGMENT_SHIFT));
    return true;
  }
  return false;
}

// Where one call to YCPUFetchNextInstruction() has got to.
//
// Scratch for a single decode, and nothing more. What survives between
// instructions is the window itself, in YCPUState.instruction_fetch_window;
// this is the cursor walking it, and it is thrown away when the instruction
// has been decoded.
//
// It is a struct because YCPUFetchNextInstructionByte() has to advance the
// cursor and is called from five places in the decode, so the cursor has to be
// passed by pointer. Kept as three loose locals it would have to be passed as
// three out-parameters, and taking the address of each is what stops a
// compiler keeping them in registers - which is the whole point of the
// arrangement, since this is the hottest loop in the emulator.
//
// The two byte positions are the same position expressed twice, deliberately:
//
//   - next_byte_offset is where the cursor is in the segment, and is what
//     yields the instruction's size and what the byte-at-a-time path needs. It
//     is not the CPU's IP register, which has to keep naming the instruction
//     being decoded until YCPUTick() advances it by instruction.size - so a
//     failed decode leaves IP alone, and the control flow instructions can add
//     their displacement to the address of the instruction after this one.
//   - next_byte is where the cursor is in the host's memory, and is cached
//     rather than derived because deriving it costs a shift, an add, a
//     subtract and an add per byte where advancing it costs an increment.
//
// bytes_remaining bounds the direct reads. Where the host hands out no window
// it is zero, and every byte takes the ordinary path through read_memory_byte
// - an indirect call per byte, two to six times per instruction, which is what
// the window exists to avoid.
typedef struct YCPUInstructionFetchState {
  // The offset within CS of the next byte to read.
  uint16_t next_byte_offset;
  // Whether YCPUFetchNextInstructionByte() may fall back to
  // YCPUReadRawMemoryByte() when bytes_remaining reaches zero. True for the
  // first instruction of a block and standalone fetches, false during
  // decode-ahead so speculative decoding never crosses a page, segment or open
  // fetch window boundary or triggers a page fault.
  bool can_use_slow_path;
  // Set when bytes_remaining ran out with can_use_slow_path false.
  bool was_truncated;
  // The next byte to read, and how many may be read directly from it. NULL and
  // zero where there is no window.
  const uint8_t* next_byte;
  uint32_t bytes_remaining;
} YCPUInstructionFetchState;

// Reads the next instruction byte, from the window where one is open and from
// the memory map where one is not.
//
// Either way the read goes straight to memory rather than through
// YCPUReadMemoryOperandByte, so that the fetch is not charged for time on the
// data bus. The 8088 fetches ahead into a queue while the previous instruction
// executes, so most of that time is already paid for by the instruction being
// executed - and the published per-instruction figures the cycle table is
// built from assume the queue is full.
Y_FILE_PRIVATE inline Y_HOT uint8_t YCPUFetchNextInstructionByte(
    YCPUState* cpu, YCPUInstructionFetchState* fetch_state) {
  if (fetch_state->bytes_remaining > 0) {
    --fetch_state->bytes_remaining;
    ++fetch_state->next_byte_offset;
    return *fetch_state->next_byte++;
  }
  if (!fetch_state->can_use_slow_path) {
    fetch_state->was_truncated = true;
    return 0;
  }
  return YCPUReadRawMemoryByte(
      cpu, YCPUToRawAddress(cpu, Y_CPU_CS, fetch_state->next_byte_offset++));
}

// If an address is paged and its page is in a frame, points the fetch window
// at that frame and returns true. The window covers only that one page,
// because the next page's frame can be anywhere, so running or jumping onto
// another page comes back here. Doing this without asking the host saves a
// call and a memory map lookup each time.
Y_FILE_PRIVATE Y_HOT Y_NOINLINE bool YCPUOpenPagedFetchWindow(
    YCPUState* cpu, uint32_t raw_address) {
  const YCPUPagedDataWindow* paged = &cpu->paged_data_window;

  // How far into the paged range the address is. An address below start
  // wraps to a huge value, so this one unsigned compare rejects addresses on
  // both sides of the range, and every address when size is 0.
  const uint32_t offset = raw_address - paged->start;
  if (offset >= paged->size) {
    return false;
  }

  // The page the address is in, and the page's entry in the page table.
  const uint32_t page = offset >> paged->page_shift;
  const uint16_t entry = paged->pages[page];

  // Fetching only reads, so RESIDENT is all it needs. Without it the host is
  // asked instead, through the caller's get_instruction_fetch_window.
  if (!(entry & Y_CPU_PAGED_DATA_RESIDENT)) {
    return false;
  }

  // The window covers one page: its guest addresses start at the offset
  // rounded down to a page boundary, and run for one page.
  const uint32_t page_size = (uint32_t)1 << paged->page_shift;
  const uint32_t page_offset = offset & ~(page_size - 1);
  YCPUInstructionFetchWindow* window = &cpu->instruction_fetch_window;

  // Its bytes are the page's frame, and its guest addresses those of the page.
  // With 256-byte pages starting at 0x10000, a fetch from 0x11234 in a page
  // held in frame 5 opens frames + 0x500 as guest addresses 0x11200 to
  // 0x112FF.
  window->data = YCPUGetPagedFrame(paged, entry);
  window->start = paged->start + page_offset;
  window->end = window->start + page_size;
  return true;
}

// Points a fetch at whatever can be read directly from CS:ip.
Y_FILE_PRIVATE Y_HOT void YCPUInitInstructionFetchState(
    YCPUState* cpu, uint16_t ip, YCPUInstructionFetchState* fetch_state) {
  fetch_state->next_byte_offset = ip;
  fetch_state->can_use_slow_path = true;
  fetch_state->was_truncated = false;
  fetch_state->next_byte = NULL;
  fetch_state->bytes_remaining = 0;

  // Note that there is deliberately no early out for a host that supplies no
  // get_instruction_fetch_window, even though everything below is wasted on
  // one. Such a host reads every byte through an indirect call already, so it
  // would save a handful of arithmetic against several calls - and the test to
  // skip it would be paid by the hosts that do supply one, which is every host
  // that cares about the speed. Measured on x86-64, adding it grew
  // YCPUFetchNextInstruction by 11 bytes.
  const uint32_t raw_address = YCPUToRawAddress(cpu, Y_CPU_CS, ip);

  const YCPUInstructionFetchWindow* const window =
      &cpu->instruction_fetch_window;
  if (window->data == NULL || raw_address < window->start ||
      raw_address >= window->end) {
    // Nothing open covers this address, so open a window that does: its page's
    // frame if it is paged and in one, and otherwise whatever the host offers.
    // The host fills one in, or sets its data to NULL to decline.
    if (YCPUOpenPagedFetchWindow(cpu, raw_address)) {
      // Opened.
    } else if (cpu->config.get_instruction_fetch_window != NULL) {
      cpu->config.get_instruction_fetch_window(cpu, raw_address);
    } else {
      cpu->instruction_fetch_window.data = NULL;
    }
  }
  // Usually the window was already open and already covered the address, which
  // costs a compare rather than a call: a window spans a whole memory region,
  // so both straight-line execution and a jump backwards within that region
  // land inside the one already open.
  if (window->data != NULL && raw_address >= window->start &&
      raw_address < window->end) {
    fetch_state->next_byte = window->data + (raw_address - window->start);
    fetch_state->bytes_remaining = window->end - raw_address;
  }

  // IP is 16 bits and wraps within the segment where the linear address does
  // not, so the fetch has to stop where the wrap would be. Past that point the
  // ordinary path recomputes the address from the wrapped IP and gets it
  // right.
  const uint32_t bytes_until_wrap = (uint32_t)Y_CPU_SEGMENT_SIZE - (uint32_t)ip;
  if (fetch_state->bytes_remaining > bytes_until_wrap) {
    fetch_state->bytes_remaining = bytes_until_wrap;
  }
}

// Returns the number of displacement bytes based on the ModR/M byte.
Y_FILE_PRIVATE uint8_t YCPUGetDisplacementSize(uint8_t mod, uint8_t rm) {
  switch (mod) {
    case 0:
      // Special case: 16-bit displacement
      return rm == 6 ? 2 : 0;
    case 1:
    case 2:
      // 8 or 16-bit displacement
      return mod;
    default:
      // No displacement
      return 0;
  }
}

// Returns the number of immediate bytes in an instruction.
Y_FILE_PRIVATE uint8_t YCPUGetImmediateSize(
    const YCPUOpcodeMetadata* metadata, uint8_t opcode, uint8_t reg) {
  switch (opcode) {
    // TEST r/m8, imm8
    case 0xF6:
    // TEST r/m16, imm16
    case 0xF7:
      // REG 0 and REG 1 are both TEST, which carries an immediate; the other
      // REG values do not. The 8086/8088 does not decode bit 0 of the REG
      // field here, which is what makes REG 1 an alias of REG 0.
      return reg <= 1 ? opcode - 0xF5 : 0;
    default:
      return metadata->immediate_size;
  }
}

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

Y_FILE_PRIVATE Y_NOINLINE uint8_t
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

// Decodes a single instruction from an already-initialized fetch cursor.
Y_FILE_PRIVATE Y_HOT YCPUFetchNextInstructionStatus
YCPUDecodeInstructionFromFetchState(
    YCPUState* cpu, YCPUInstructionFetchState* fetch_state,
    YCPUInstruction* instruction) {
  // Clear prefixes up front since YCPUApplyPrefixByte() writes them only when a
  // prefix is present. Every other field an executing instruction reads is
  // settled where it becomes known.
  instruction->prefixes = 0;

  uint8_t current_byte;
  const uint16_t original_ip = fetch_state->next_byte_offset;

  // Prefix
  //
  // The count is local because nothing outside this loop wants it: what the
  // prefixes selected is in the instruction, and the bytes they occupied are
  // in its size. It exists only to stop a run of prefix bytes from fetching
  // forever - see Y_CPU_MAX_PREFIX_BYTES.
  uint8_t prefix_size = 0;
  current_byte = YCPUFetchNextInstructionByte(cpu, fetch_state);
  while (YCPUApplyPrefixByte(instruction, current_byte)) {
    if (++prefix_size > Y_CPU_MAX_PREFIX_BYTES) {
      return Y_CPU_FETCH_PREFIX_TOO_LONG;
    }
    current_byte = YCPUFetchNextInstructionByte(cpu, fetch_state);
  }

  // Opcode
  instruction->opcode = current_byte;
  const YCPUOpcodeMetadata* metadata = &YCPUOpcodeTable[instruction->opcode];

  // ModR/M
  //
  // The REG field is kept in a local, because the immediate size below is
  // computed whether or not the instruction carries a ModR/M byte.
  uint8_t reg = 0;
  uint8_t ea_cycles = 0;
  bool is_mod3 = false;
  if (metadata->has_modrm) {
    uint8_t mod_rm_byte = YCPUFetchNextInstructionByte(cpu, fetch_state);
    reg = (mod_rm_byte >> 3) & 0x07;
    instruction->mod_rm.mod = (mod_rm_byte >> 6) & 0x03;
    instruction->mod_rm.reg = reg;
    instruction->mod_rm.rm = mod_rm_byte & 0x07;
    is_mod3 = instruction->mod_rm.mod == 3;

    // Displacement, sign-extended to 16 bits here so
    // YCPUGetMemoryOperandAddress can add it unconditionally without switching
    // on displacement size.
    const uint8_t displacement_size = YCPUGetDisplacementSize(
        instruction->mod_rm.mod, instruction->mod_rm.rm);
    if (displacement_size == 1) {
      instruction->displacement =
          (uint16_t)(int16_t)(int8_t)YCPUFetchNextInstructionByte(
              cpu, fetch_state);
    } else if (displacement_size == 2) {
      const uint8_t low = YCPUFetchNextInstructionByte(cpu, fetch_state);
      const uint8_t high = YCPUFetchNextInstructionByte(cpu, fetch_state);
      instruction->displacement =
          (uint16_t)(((uint16_t)high << 8) | (uint16_t)low);
    } else {
      instruction->displacement = 0;
    }
    ea_cycles = YCPUGetEffectiveAddressCycles(instruction);
  }

  // Immediate operand. Direct far CALL/JMP (0x9A, 0xEA) carry 4 bytes with no
  // ModR/M byte, so their 16-bit target offset goes in immediate and their
  // 16-bit target segment in displacement.
  const uint8_t immediate_size =
      YCPUGetImmediateSize(metadata, instruction->opcode, reg);
  if (immediate_size == 1) {
    instruction->immediate = YCPUFetchNextInstructionByte(cpu, fetch_state);
  } else if (immediate_size == 2) {
    const uint8_t low = YCPUFetchNextInstructionByte(cpu, fetch_state);
    const uint8_t high = YCPUFetchNextInstructionByte(cpu, fetch_state);
    instruction->immediate = (uint16_t)(((uint16_t)high << 8) | (uint16_t)low);
  } else if (immediate_size == 4) {
    const uint8_t offset_low = YCPUFetchNextInstructionByte(cpu, fetch_state);
    const uint8_t offset_high = YCPUFetchNextInstructionByte(cpu, fetch_state);
    const uint8_t segment_low = YCPUFetchNextInstructionByte(cpu, fetch_state);
    const uint8_t segment_high = YCPUFetchNextInstructionByte(cpu, fetch_state);
    instruction->immediate =
        (uint16_t)(((uint16_t)offset_high << 8) | (uint16_t)offset_low);
    instruction->displacement =
        (uint16_t)(((uint16_t)segment_high << 8) | (uint16_t)segment_low);
  }

  instruction->size = (uint8_t)(fetch_state->next_byte_offset - original_ip);

  // What the instruction costs before it runs. Settled here because metadata
  // is already in hand, so the base cost is read from an entry the decode has
  // loaded rather than indexed again from the caller.
  instruction->base_cycles = (uint8_t)(metadata->base_cycles + ea_cycles);
  instruction->form = YCPUClassifyInstructionForm(instruction, is_mod3);

  return Y_CPU_FETCH_SUCCESS;
}

Y_PUBLIC YCPUFetchNextInstructionStatus
YCPUFetchNextInstruction(YCPUState* cpu, YCPUInstruction* instruction) {
  YCPUInstructionFetchState fetch_state;
  YCPUInitInstructionFetchState(cpu, cpu->registers[Y_CPU_IP], &fetch_state);
  return YCPUDecodeInstructionFromFetchState(cpu, &fetch_state, instruction);
}

// ============================================================================
// Decode cache (block pool)
// ============================================================================

// Resolves a non-negative byte offset stored in decode_cache_index to its pool
// slot. Taking int32_t avoids an extra zero-extend/reload after a signed < 0
// emptiness test on Cortex-M0+.
Y_FILE_PRIVATE Y_ALWAYS_INLINE YCPUDecodeCacheEntry*
YCPUDecodeCacheEntryAtOffset(YCPUDecodeCacheEntry* cache, int32_t byte_offset) {
  return (YCPUDecodeCacheEntry*)(void*)((uint8_t*)cache + byte_offset);
}

// Returns a pointer to the 4-way set in decode_cache_index for address.
// Folding both page and segment bits into the low bits avoids collisions
// between code at matching offsets across pages or segments while compiling to
// four shifts/XORs on a Cortex-M0+ (where a 32-bit constant multiply expands
// to ~14 instructions).
Y_FILE_PRIVATE Y_ALWAYS_INLINE uint16_t* YCPUDecodeCacheIndexSet(
    const YCPUState* cpu, uint32_t address) {
  const uint32_t hash = address ^ (address >> 8) ^ (address >> 14);
  const uint32_t byte_offset = (hash << 3) & cpu->decode_cache_index_set_mask;
  return (uint16_t*)(void*)((uint8_t*)cpu->decode_cache_index + byte_offset);
}

// Pushes a pool slot byte offset into way 0 of a 4-way set, shifting the
// existing entries down and dropping way 3. Stale entries left behind by
// ring-pool eviction or page invalidation are rejected by the address and
// generation tags on lookup and age out here without an extra scan or remove.
Y_FILE_PRIVATE Y_ALWAYS_INLINE void YCPUDecodeCacheIndexPush(
    uint16_t* set, uint16_t slot_offset) {
  set[3] = set[2];
  set[2] = set[1];
  set[1] = set[0];
  set[0] = slot_offset;
}

enum {
  // IN and OUT are two families of four - 0xE4-0xE7 takes the port number as
  // an immediate, 0xEC-0xEF takes it in DX - differing only in bit 3. Leaving
  // that bit free along with the two that select direction and width matches
  // both families and nothing else.
  Y_CPU_PORT_INSTRUCTION_MASK = 0xF4,
  Y_CPU_PORT_INSTRUCTION_VALUE = 0xE4,
};

// Whether an opcode reads or writes an I/O port.
Y_FILE_PRIVATE Y_ALWAYS_INLINE bool YCPUIsPortInstruction(uint8_t opcode) {
  return (opcode & Y_CPU_PORT_INSTRUCTION_MASK) == Y_CPU_PORT_INSTRUCTION_VALUE;
}

// Whether an instruction can transfer control, modify CS/IP, or access an I/O
// port. A block ends after any such instruction (and before a port instruction)
// so that every non-final slot in a block falls through sequentially to a
// non-port instruction in the immediately following slot.
Y_FILE_PRIVATE bool YCPUInstructionEndsBlock(
    const YCPUInstruction* instruction) {
  const uint8_t opcode = instruction->opcode;
  // Conditional jumps (0x70-0x7F and undocumented 0x60-0x6F aliases).
  if (opcode >= 0x60 && opcode <= 0x7F) {
    return true;
  }
  // RET/RETF (with 0xC0-0xC1, 0xC8-0xC9 aliases), INT 3, INT n, INTO, IRET.
  if ((opcode >= 0xC0 && opcode <= 0xC3) ||
      (opcode >= 0xC8 && opcode <= 0xCF)) {
    return true;
  }
  // LOOPNE, LOOPE, LOOP, JCXZ (0xE0-0xE3), IN/OUT (0xE4-0xE7, 0xEC-0xEF),
  // and CALL/JMP (0xE8-0xEB).
  if (opcode >= 0xE0 && opcode <= 0xEF) {
    return true;
  }
  switch (opcode) {
    // POP CS
    case 0x0F:
    // CALL ptr16:16
    case 0x9A:
      return true;
    // MOV CS, r/m16 (segment field is 2 bits; value 1 selects CS)
    case 0x8E:
      return (instruction->mod_rm.reg & 0x03) == 1;
    // Group 5: indirect CALL/JMP (REG 2-5)
    case 0xFF:
      return instruction->mod_rm.reg >= 2 && instruction->mod_rm.reg <= 5;
    default:
      return false;
  }
}

// Builds the lookup tag for a 20-bit linear address and 8-bit page generation
// (invalid bit clear, block-end bit clear).
Y_FILE_PRIVATE Y_ALWAYS_INLINE uint32_t
YCPUDecodeCacheMakeTag(uint32_t address, uint8_t generation) {
  return address |
         ((uint32_t)generation << Y_CPU_DECODE_CACHE_TAG_GENERATION_SHIFT);
}

// Whether a slot's packed tag matches expected_tag (ignoring the block-end bit
// in bit 30, while still requiring the invalid bit in bit 28 to be clear).
// Shifting left by 2 drops bits 31..30 and sets the zero flag in one shift.
Y_FILE_PRIVATE Y_ALWAYS_INLINE bool YCPUDecodeCacheTagMatches(
    uint32_t tag, uint32_t expected_tag) {
  return ((tag ^ expected_tag) << 2) == 0;
}

Y_PUBLIC void YCPUInvalidateDecodeCache(YCPUState* cpu) {
  cpu->did_write_code_page = true;
  YCPUDecodeCacheEntry* const cache = cpu->decode_cache;
  if (cache == NULL) {
    return;
  }
  const uint32_t num_entries = cpu->decode_cache_num_entries;
  for (uint32_t i = 0; i < num_entries; ++i) {
    cache[i].tag = (uint32_t)Y_CPU_DECODE_CACHE_INVALID_TAG;
  }
  uint16_t* const index = cpu->decode_cache_index;
  const uint32_t num_index_entries =
      ((uint32_t)cpu->decode_cache_index_set_mask / sizeof(uint16_t)) +
      Y_CPU_DECODE_CACHE_INDEX_WAYS;
  for (uint32_t i = 0; i < num_index_entries; ++i) {
    index[i] = Y_CPU_DECODE_CACHE_EMPTY_INDEX;
  }
  for (uint32_t page = 0; page < Y_CPU_NUM_CODE_PAGES; ++page) {
    cpu->code_page_generation[page] = 0;
  }
  cpu->decode_cache_head = 0;
}

Y_PUBLIC Y_NOINLINE void YCPUInvalidateDecodeCachePage(
    YCPUState* cpu, uint32_t page) {
  page &= Y_CPU_NUM_CODE_PAGES - 1;
  cpu->code_page_generation[page] = 0;
  cpu->did_write_code_page = true;
  YCPUDecodeCacheEntry* const cache = cpu->decode_cache;
  if (cache == NULL) {
    return;
  }
  const uint32_t num_entries = cpu->decode_cache_num_entries;
  for (uint32_t i = 0; i < num_entries; ++i) {
    const uint32_t tag = cache[i].tag;
    if ((tag & (uint32_t)Y_CPU_DECODE_CACHE_TAG_INVALID) == 0 &&
        ((tag & (uint32_t)Y_CPU_DECODE_CACHE_TAG_ADDRESS_MASK) >>
         Y_CPU_CODE_PAGE_SHIFT) == page) {
      cache[i].tag = (uint32_t)Y_CPU_DECODE_CACHE_INVALID_TAG;
    }
  }
}

// Decodes a single instruction into scratch when no decode cache is active.
// Returns &scratch on success or NULL on fetch failure. Kept out of line so
// the cached lookup path has no YCPUInstructionFetchState stack frame on hits.
Y_FILE_PRIVATE Y_NOINLINE YCPUDecodeCacheEntry*
YCPUFetchNextInstructionUncached(
    YCPUState* cpu, uint16_t ip, YCPUDecodeCacheEntry* scratch) {
  scratch->tag = (uint32_t)Y_CPU_DECODE_CACHE_INVALID_TAG;
  YCPUInstructionFetchState fetch_state;
  YCPUInitInstructionFetchState(cpu, ip, &fetch_state);
  if (YCPUDecodeInstructionFromFetchState(
          cpu, &fetch_state, &scratch->instruction) != Y_CPU_FETCH_SUCCESS) {
    return NULL;
  }
  return scratch;
}

// Decodes a straight-line block starting at CS:ip into consecutive slots at the
// head of the ring pool, overwriting the oldest slots lazily. Returns the first
// slot of the decoded block, or NULL on fetch failure.
//
// Kept out of line with a single call site to
// YCPUDecodeInstructionFromFetchState() so the decoder is not duplicated.
Y_FILE_PRIVATE Y_HOT Y_NOINLINE YCPUDecodeCacheEntry* YCPUDecodeBlock(
    YCPUState* cpu, uint16_t ip, uint32_t address, uint8_t generation,
    uint16_t* first_set) {
  YCPUDecodeCacheEntry* const cache = cpu->decode_cache;
  const uint32_t num_entries = cpu->decode_cache_num_entries;
  const uint16_t first_slot = cpu->decode_cache_head;

  YCPUInstructionFetchState fetch_state;
  YCPUInitInstructionFetchState(cpu, ip, &fetch_state);

  uint32_t slot = first_slot;
  uint32_t current_address = address;
  uint32_t current_ip = ip;
  YCPUDecodeCacheEntry* const first = &cache[first_slot];

  for (uint32_t count = 0;
       count < Y_CPU_DECODE_CACHE_MAX_BLOCK_LENGTH && slot < num_entries;
       ++count) {
    if (count > 0 && fetch_state.bytes_remaining == 0) {
      break;
    }

    // Disown whatever this slot used to hold before decoding into it so a
    // failed, truncated or uncacheable decode never leaves a matchable entry
    // behind for a stale index pointer.
    YCPUDecodeCacheEntry* const slot_entry = &cache[slot];
    slot_entry->tag = (uint32_t)Y_CPU_DECODE_CACHE_INVALID_TAG;

    const YCPUFetchNextInstructionStatus status =
        YCPUDecodeInstructionFromFetchState(
            cpu, &fetch_state, &slot_entry->instruction);
    if (count == 0) {
      if (status != Y_CPU_FETCH_SUCCESS) {
        return NULL;
      }
      const uint32_t size = slot_entry->instruction.size;
      if ((current_address & Y_CPU_CODE_PAGE_OFFSET_MASK) + size >
              Y_CPU_CODE_PAGE_SIZE ||
          current_ip + size > Y_CPU_SEGMENT_SIZE) {
        return first;
      }
      if (generation == 0) {
        generation = 1;
        cpu->code_page_generation[current_address >> Y_CPU_CODE_PAGE_SHIFT] = 1;
      }
    } else {
      if (status != Y_CPU_FETCH_SUCCESS || fetch_state.was_truncated ||
          YCPUIsPortInstruction(slot_entry->instruction.opcode)) {
        break;
      }
      cache[slot - 1].tag &= ~(uint32_t)Y_CPU_DECODE_CACHE_TAG_BLOCK_END;
    }

    slot_entry->tag = YCPUDecodeCacheMakeTag(current_address, generation) |
                      (uint32_t)Y_CPU_DECODE_CACHE_TAG_BLOCK_END;
    YCPUDecodeCacheIndexPush(
        count == 0 ? first_set : YCPUDecodeCacheIndexSet(cpu, current_address),
        (uint16_t)(slot * sizeof(YCPUDecodeCacheEntry)));

    const uint32_t size = slot_entry->instruction.size;
    current_address += size;
    current_ip += size;
    ++slot;

    if (YCPUInstructionEndsBlock(&slot_entry->instruction) ||
        (current_address & Y_CPU_CODE_PAGE_OFFSET_MASK) == 0 ||
        current_ip >= Y_CPU_SEGMENT_SIZE) {
      break;
    }

    if (count == 0) {
      // Bound speculative decode-ahead to the current code page, segment and
      // open fetch window so it never triggers a page fault or MMIO read.
      const uint32_t page_remaining =
          Y_CPU_CODE_PAGE_SIZE -
          (current_address & Y_CPU_CODE_PAGE_OFFSET_MASK);
      const uint32_t segment_remaining = Y_CPU_SEGMENT_SIZE - current_ip;
      uint32_t max_bytes = fetch_state.bytes_remaining;
      if (max_bytes > page_remaining) {
        max_bytes = page_remaining;
      }
      if (max_bytes > segment_remaining) {
        max_bytes = segment_remaining;
      }
      fetch_state.bytes_remaining = max_bytes;
      fetch_state.can_use_slow_path = false;
      fetch_state.was_truncated = false;
    }
  }

  cpu->decode_cache_head = (uint16_t)(slot < num_entries ? slot : 0);
  return first;
}

// Slow path after way 0 of the index set missed: probes ways 1..3 (promoting a
// hit to way 0 so the next lookup hits the inline fast path) and falls back to
// decoding a new block on a full miss. Four register arguments and pointer
// return keep YCPUTick() free of stack argument spills.
Y_FILE_PRIVATE Y_HOT Y_NOINLINE YCPUDecodeCacheEntry*
YCPUFetchNextInstructionSlow(
    YCPUState* cpu, uint16_t ip, uint32_t address, uint16_t* set) {
  const uint8_t generation =
      cpu->code_page_generation[address >> Y_CPU_CODE_PAGE_SHIFT];
  if (generation != 0) {
    const uint32_t expected_tag = YCPUDecodeCacheMakeTag(address, generation);
    YCPUDecodeCacheEntry* const cache = cpu->decode_cache;
    for (uint32_t i = 1; i < Y_CPU_DECODE_CACHE_INDEX_WAYS; ++i) {
      const int16_t slot_offset = (int16_t)set[i];
      if (slot_offset < 0) {
        continue;
      }
      YCPUDecodeCacheEntry* const candidate =
          YCPUDecodeCacheEntryAtOffset(cache, slot_offset);
      if (YCPUDecodeCacheTagMatches(candidate->tag, expected_tag)) {
        for (uint32_t j = i; j > 0; --j) {
          set[j] = set[j - 1];
        }
        set[0] = (uint16_t)slot_offset;
        return candidate;
      }
    }
  }
  return YCPUDecodeBlock(cpu, ip, address, generation, set);
}

// Fetches the next instruction at CS:IP. Checks way 0 of the 4-way index
// inline (serving ~98% of index hits on dos-boot and 76-95% across the seven
// DOS commands, without a call or multiply) and delegates ways 1..3 and block
// decoding to out-of-line helpers. Returns NULL on fetch failure
// (Y_CPU_FETCH_PREFIX_TOO_LONG).
Y_FILE_PRIVATE Y_ALWAYS_INLINE YCPUDecodeCacheEntry*
YCPUFetchNextInstructionCached(YCPUState* cpu, YCPUDecodeCacheEntry* scratch) {
  const uint16_t ip = cpu->registers[Y_CPU_IP];
  YCPUDecodeCacheEntry* const cache = cpu->decode_cache;
  if (cache == NULL) {
    return YCPUFetchNextInstructionUncached(cpu, ip, scratch);
  }

  const uint32_t address = YCPUToRawAddress(cpu, Y_CPU_CS, ip);
  uint16_t* const set = YCPUDecodeCacheIndexSet(cpu, address);
  const int16_t slot0 = (int16_t)set[0];
  // Every cleared or invalidated slot carries Y_CPU_DECODE_CACHE_TAG_INVALID,
  // which expected_tag never sets, so a disowned slot never matches even when
  // the page's generation is 0.
  if (slot0 >= 0) {
    YCPUDecodeCacheEntry* const candidate =
        YCPUDecodeCacheEntryAtOffset(cache, slot0);
    const uint8_t generation =
        cpu->code_page_generation[address >> Y_CPU_CODE_PAGE_SHIFT];
    if (YCPUDecodeCacheTagMatches(
            candidate->tag, YCPUDecodeCacheMakeTag(address, generation))) {
      return candidate;
    }
  }
  return YCPUFetchNextInstructionSlow(cpu, ip, address, set);
}

// ============================================================================
// Execution
// ============================================================================

// Runs an instruction whose opcode table entry the caller already has, and
// which the caller has already established the entry agrees with. Called only
// from YCPUExecuteInstruction() (not on the YCPUTick() path); its Y_HOT
// Y_NOINLINE marks (20 bytes in SRAM) are left untouched to avoid shifting
// surrounding layout without a dedicated measurement.
Y_FILE_PRIVATE Y_HOT Y_NOINLINE YCPUInstructionResult
YCPUExecuteDecodedInstruction(
    YCPUState* cpu, YCPUInstruction* instruction,
    const YCPUOpcodeMetadata* metadata) {
  // Run the instruction handler.
  YCPUInstructionContext context = {
      .cpu = cpu,
      .instruction = instruction,
      .metadata = metadata,
  };
  return metadata->handler(&context);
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

typedef YCPUStepResult (*YCPUFormHandler)(
    YCPUState* cpu, YCPUInstruction* instruction);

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

Y_FILE_PRIVATE const YCPUFormHandler YCPUFormHandlers[Y_CPU_NUM_FORMS] = {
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

// Runs a decoded instruction by looking up its opcode table entry.
Y_PUBLIC Y_HOT YCPUInstructionResult
YCPUExecuteInstruction(YCPUState* cpu, YCPUInstruction* instruction) {
  const YCPUOpcodeMetadata* metadata = &YCPUOpcodeTable[instruction->opcode];
  return YCPUExecuteDecodedInstruction(cpu, instruction, metadata);
}

// Save state and vector to the handler for an interrupt.
Y_FILE_PRIVATE void YCPUDispatchInterrupt(
    YCPUState* cpu, uint8_t interrupt_number) {
  // Prepare for interrupt processing.
  cpu->is_halted = false;
  YCPUPushValue(cpu, cpu->flags);
  YCPUSetFlag(cpu, Y_CPU_IF, false);
  YCPUSetFlag(cpu, Y_CPU_TF, false);
  YCPUPushValue(cpu, cpu->registers[Y_CPU_CS]);
  YCPUPushValue(cpu, cpu->registers[Y_CPU_IP]);

  // Invoke the interrupt handler callback first. If the caller did not provide
  // an interrupt handler callback, handle the interrupt within the VM using the
  // Interrupt Vector Table.
  YCPUInterruptHandlerResult interrupt_handler_result =
      cpu->config.handle_interrupt
          ? cpu->config.handle_interrupt(cpu, interrupt_number)
          : Y_CPU_INTERRUPT_HANDLER_UNHANDLED;

  if (interrupt_handler_result == Y_CPU_INTERRUPT_HANDLER_HANDLED) {
    // If the interrupt was handled by the caller-provided interrupt handler
    // callback, restore state and continue execution.
    YCPUExecuteReturnFromInterrupt(cpu);
    return;
  }

  // If the interrupt was not handled by the caller-provided interrupt handler
  // callback, handle it within the VM using the Interrupt Vector Table.
  uint16_t ivt_entry_offset = interrupt_number << 2;
  cpu->registers[Y_CPU_IP] = YCPUReadRawMemoryWord(cpu, ivt_entry_offset);
  cpu->registers[Y_CPU_CS] = YCPUReadRawMemoryWord(cpu, ivt_entry_offset + 2);
}

// Take a pending interrupt, if any. Returns whether one was dispatched.
Y_FILE_PRIVATE bool YCPUExecutePendingInterrupt(YCPUState* cpu) {
  // An internal interrupt goes first. It was raised by the instruction that
  // just executed, and taking it clears IF, which correctly holds off any
  // external request until the handler re-enables interrupts.
  if (cpu->has_pending_internal_interrupt) {
    const uint8_t interrupt_number = cpu->pending_internal_interrupt_number;
    YCPUClearInternalInterrupt(cpu);
    YCPUDispatchInterrupt(cpu, interrupt_number);
    return true;
  }

  // An external request on the INTR pin is only taken while interrupts are
  // enabled. Acknowledging it is what produces its vector - there is nothing to
  // latch beforehand, and the controller keeps requesting until acknowledged.
  //
  // The hint is read first where the host supplies one. It is a load against an
  // indirect call into a controller that almost always reports nothing, and
  // this runs at every instruction boundary. A host that supplies none is
  // asked every time.
  const bool* const request_hint = cpu->config.interrupt_request_hint;
  uint8_t intr_vector;
  if (YCPUGetFlag(cpu, Y_CPU_IF) && (request_hint == NULL || *request_hint) &&
      cpu->config.acknowledge_interrupt &&
      cpu->config.acknowledge_interrupt(cpu, &intr_vector)) {
    YCPUDispatchInterrupt(cpu, intr_vector);
    return true;
  }

  return false;
}

// ============================================================================
// Runs of instructions
// ============================================================================
//
// A tick runs several instructions back to back where it can. What that saves
// is the round trip: YPlatformTick()'s deadline test and stop checks, and
// YCPUTick()'s own prologue and epilogue, all of which are per tick rather than
// per instruction.
//
// Two things bound a run: YCPUTick()'s max_run_cycles, so that a device
// deadline is not passed over, and Y_CPU_MAX_INSTRUCTIONS_PER_TICK.

Y_PUBLIC Y_HOT YCPUTickResult
YCPUTick(YCPUState* cpu, uint16_t max_run_cycles) {
  // Whether this tick ran an instruction. A halted CPU runs none until an
  // interrupt wakes it.
  bool did_execute_instruction = false;

  // A halted CPU still consumes time - it is sitting in a wait state, not
  // stopped - so a tick that runs no instruction still has to advance the
  // clock, or the timer that is meant to wake it would never tick either.
  cpu->pending_cycles = 0;
  cpu->cycles_this_tick = Y_CPU_HALTED_CYCLES;

  // The trap flag is sampled before the instruction runs, not after. An
  // instruction that sets TF - POPF or IRET - must not trap on itself, and one
  // that clears TF still traps once for the instruction it was set during.
  const bool was_trap_flag_set = YCPUGetFlag(cpu, Y_CPU_TF);

  // Execute next CPU instruction if not halted.
  if (!cpu->is_halted) {
    YCPUDecodeCacheEntry scratch;
    YCPUDecodeCacheEntry* entry = NULL;

    // Everything that forces a single-instruction tick is folded into the
    // instruction countdown once up front: TF, a zero cycle budget, no decode
    // cache, no interrupt request hint, or an already-asserted request hint.
    // While the hint reads false on entry, no non-port instruction in the run
    // can raise an external IRQ (devices only advance between ticks, and port
    // writes end the run).
    const bool* const request_hint = cpu->config.interrupt_request_hint;
    uint32_t remaining =
        (was_trap_flag_set || max_run_cycles == 0 ||
         cpu->decode_cache == NULL || request_hint == NULL || *request_hint)
            ? 1u
            : (uint32_t)Y_CPU_MAX_INSTRUCTIONS_PER_TICK;

    for (;;) {
      if (entry == NULL) {
        entry = YCPUFetchNextInstructionCached(cpu, &scratch);
        if (entry == NULL) {
          if (did_execute_instruction) {
            // Leave a failing fetch mid-run to the next tick so CS:IP and error
            // reporting match the first instruction of a tick.
            break;
          }
          // CS:IP, which the logger adds, is where the fetch started.
          Y_CPU_ERROR(
              "instruction_fetch_failed",
              Y_LOG_INT("status", Y_CPU_FETCH_PREFIX_TOO_LONG));
          return Y_CPU_TICK_INVALID;
        }
        cpu->did_write_code_page = false;
        // A port handler calls YPlatformSync(), making it the one instruction
        // that looks at the clock - and part way through a run the clock stops
        // short of the instructions already run in it, since a tick's cost is
        // reported once it is over. Ending before one leaves every port access
        // the first instruction of its tick.
        if (did_execute_instruction &&
            YCPUIsPortInstruction(entry->instruction.opcode)) {
          break;
        }
      }
      did_execute_instruction = true;

      YCPUInstruction* const instruction = &entry->instruction;
      cpu->registers[Y_CPU_IP] += instruction->size;

      // What the instruction costs before it runs came with the decode; its
      // bus traffic and anything that depends on its operands it charges
      // itself as it runs. A run accumulates all of it, which is what the
      // budget below is spent against.
      YCPUAddCycles(cpu, instruction->base_cycles);

      // Step 2: Execute the instruction.
      const YCPUStepResult step_result =
          YCPUFormHandlers[instruction->form](cpu, instruction);
      if (step_result != Y_CPU_STEP_CONTINUE) {
        if (step_result == Y_CPU_STEP_INVALID) {
          // IP has already moved past the instruction and no invalid handler
          // modifies CS or IP before rejecting, so recover the instruction's
          // own address here without keeping it live across every call.
          Y_CPU_ERROR(
              "invalid_instruction", Y_LOG_HEX8("opcode", instruction->opcode),
              Y_LOG_HEX16("instruction_cs", cpu->registers[Y_CPU_CS]),
              Y_LOG_HEX16(
                  "instruction_ip",
                  (uint16_t)(cpu->registers[Y_CPU_IP] - instruction->size)));
          return Y_CPU_TICK_INVALID;
        }
        if (++cpu->num_instructions_retired_low == 0) {
          ++cpu->num_instructions_retired_high;
        }
        break;
      }
      // The carry is a branch not taken until 2^32 instructions have run;
      // see num_instructions_retired_low for why the count is split.
      if (++cpu->num_instructions_retired_low == 0) {
        ++cpu->num_instructions_retired_high;
      }

      // Step 3: Carry on into the next instruction where the instruction
      // countdown and cycle budget both allow. Fall straight through to the
      // next pool slot within a live block (blocks never contain a port
      // instruction past slot 0), or look up / decode the target block at a
      // block boundary or after a write to this block's code page.
      if (--remaining == 0 || cpu->pending_cycles >= max_run_cycles) {
        break;
      }
      if (!YCPUIsDecodeCacheEntryBlockEnd(entry) && !cpu->did_write_code_page) {
        ++entry;
      } else {
        entry = NULL;
      }
    }
    cpu->cycles_this_tick = cpu->pending_cycles;
  }

  // Step 4: Handle a pending interrupt. This runs even while halted, because
  // an interrupt is the only thing that can clear the halted state -
  // YCPUExecutePendingInterrupt() resets is_halted when it dispatches one.
  const bool did_dispatch_interrupt = YCPUExecutePendingInterrupt(cpu);

  // Step 5: The trap flag raises a single-step interrupt after an instruction
  // executes, so a halted CPU must not trap - otherwise the trap would wake it
  // and then fire again on every subsequent tick.
  //
  // Single-stepping is the lowest priority of the interrupt sources recognized
  // at an instruction boundary, so an interrupt dispatched above takes its
  // place rather than both firing.
  if (did_execute_instruction && was_trap_flag_set && !did_dispatch_interrupt) {
    YCPURaiseInternalInterrupt(cpu, Y_CPU_INTERRUPT_SINGLE_STEP);
    YCPUExecutePendingInterrupt(cpu);
  }

  // This reports what the tick did, not what state the CPU ended up in. A tick
  // that executes HLT ran an instruction, so it reports Y_CPU_TICK_EXECUTED
  // even though the CPU is now halted; the ticks that follow report
  // Y_CPU_TICK_HALTED.
  return did_execute_instruction ? Y_CPU_TICK_EXECUTED : Y_CPU_TICK_HALTED;
}
