#ifndef YAX86_IMPLEMENTATION
#include "operands.h"

#include "../util/common.h"
#include "cycles.h"
#endif  // YAX86_IMPLEMENTATION

// What the unreachable arm of a width dispatch returns.
//
// YCPUWidth names two values and every switch below handles both, so nothing
// reaches these arms. They exist because C does not promise an enum object
// holds only the values its enumerators name, and a function with a return
// type has to return something.
//
// All ones in the low byte is what an 8086 reads from an address nothing
// drives, and it is a legal value at either width. 0xFFFF is not: at Y_CPU_BYTE
// it would break the zero high byte a byte-wide value is promised to have,
// which is the invariant YCPUFromOperandValue() widens by doing nothing.
enum { Y_CPU_UNREACHABLE_OPERAND_VALUE = 0xFF };

// Narrow a computed result to what an operand of the given width holds. A
// byte keeps a zero high byte, which is what makes widening it again free.
Y_MODULE_PRIVATE YCPUOperandValue
YCPUToOperandValue(YCPUWidth width, uint32_t raw_value) {
  return (YCPUOperandValue)(raw_value & YCPUMaxValue[width]);
}

// Widen an operand value for arithmetic, which is done in 32 bits so that
// nothing overflows on the way. A byte value already has a zero high byte, so
// this is where that invariant is spent rather than a width being consulted.
Y_MODULE_PRIVATE uint32_t YCPUFromOperandValue(YCPUOperandValue value) {
  return value;
}

// The same, sign-extended. This one does need the width, since which bit is
// the sign bit is exactly what the value no longer says.
//
// One test, byte or not, rather than a switch with a return after it for the
// values outside the enum that a width can still hold. That return is a third
// path, and once this is inlined GCC carries it on to the caller's next
// lookup in a table indexed by width - YCPUMaxSignedValue in IMUL and
// YCPUMulDivResultHighHalfAddress in IDIV - and warns that the index can be 2.
Y_MODULE_PRIVATE int32_t
YCPUFromSignedOperandValue(YCPUWidth width, YCPUOperandValue value) {
  if (width == Y_CPU_BYTE) {
    return (int32_t)((int8_t)value);
  }
  return (int32_t)((int16_t)value);
}

// Helper function to extract a zero-extended value from an operand.
Y_MODULE_PRIVATE uint32_t YCPUFromOperand(const YCPUOperand* operand) {
  return YCPUFromOperandValue(operand->value);
}

// Helper function to extract a sign-extended value from an operand.
Y_MODULE_PRIVATE int32_t
YCPUFromSignedOperand(YCPUWidth width, const YCPUOperand* operand) {
  return YCPUFromSignedOperandValue(width, operand->value);
}

enum {
  // The address bus is 20 bits wide. A segment base plus an offset can sum to
  // as much as 0x10FFEF, and the carry out of bit 19 goes nowhere, so an
  // address past the top of memory wraps around to the bottom.
  Y_CPU_PHYSICAL_ADDRESS_MASK = 0xFFFFF,
};

// Computes the raw address a segment register and an offset address.
Y_MODULE_PRIVATE uint32_t YCPUToRawAddress(
    const YCPUState* cpu, uint8_t segment_register_index, uint16_t offset) {
  uint16_t segment = cpu->registers[segment_register_index];
  return ((((uint32_t)segment) << 4) + (uint32_t)offset) &
         Y_CPU_PHYSICAL_ADDRESS_MASK;
}

// Read a byte through the host's callback when neither data window serves it.
// Kept out of line so YCPUReadMemoryByteOutsideDirectWindow() stays small and
// keeps the resident paged hit path straight-line fall-through.
Y_FILE_PRIVATE Y_NOINLINE uint8_t
YCPUReadMemoryByteCallback(YCPUState* cpu, uint32_t raw_address) {
  return cpu->config.read_memory_byte
             ? cpu->config.read_memory_byte(cpu, raw_address)
             : 0xFF;
}

// Read a byte at an address the direct data window does not cover: from its
// frame if the address is paged and its page is resident, and otherwise from
// the host, which brings a paged-out page in.
//
// Split out of YCPUReadRawMemoryByte() with Y_NOINLINE so every inlined access
// site stays small (keeping YCPUReadRegisterOrMemoryOperand() and its callers
// within GCC's inlining budget in SRAM). The frame offset uses
// ((frame - page) << page_shift) + offset = (frame << page_shift) +
// (offset & page_mask), avoiding a page_mask calculation and redundant NULL
// check on Cortex-M0+.
Y_FILE_PRIVATE Y_HOT Y_NOINLINE uint8_t
YCPUReadMemoryByteOutsideDirectWindow(YCPUState* cpu, uint32_t raw_address) {
  const YCPUPagedDataWindow* window = &cpu->paged_data_window;
  const uint32_t offset = raw_address - window->start;
  if (offset >= window->size) {
    return YCPUReadMemoryByteCallback(cpu, raw_address);
  }
  const uint32_t page_shift = window->page_shift;
  const uint32_t page = offset >> page_shift;
  const uint16_t entry = window->pages[page];
  if (!(entry & Y_CPU_PAGED_DATA_RESIDENT)) {
    return YCPUReadMemoryByteCallback(cpu, raw_address);
  }
  const uint32_t frame = entry & Y_CPU_PAGED_DATA_FRAME_MASK;
  return window->frames[((frame - page) << page_shift) + offset];
}

// Read a byte from memory as a uint8_t.
Y_MODULE_PRIVATE uint8_t
YCPUReadRawMemoryByte(YCPUState* cpu, uint32_t raw_address) {
  // Guest RAM, where nearly every operand lands, is reached by indexing. The
  // call below ends up indexing an array too, having gone through a function
  // pointer, the host's context and a memory map lookup to arrive at it.
  if (raw_address < cpu->direct_data_window.end) {
    return cpu->direct_data_window.data[raw_address];
  }
  return YCPUReadMemoryByteOutsideDirectWindow(cpu, raw_address);
}

// Fallback for a word read that does not fit in a single resident page.
Y_FILE_PRIVATE Y_NOINLINE uint16_t
YCPUReadMemoryWordFallback(YCPUState* cpu, uint32_t raw_address) {
  const uint8_t low_byte_value = YCPUReadRawMemoryByte(cpu, raw_address);
  const uint8_t high_byte_value = YCPUReadRawMemoryByte(
      cpu, (raw_address + 1) & Y_CPU_PHYSICAL_ADDRESS_MASK);
  return (uint16_t)((((uint16_t)high_byte_value) << 8) | low_byte_value);
}

// Read a word at an address the direct data window does not cover in one
// lookup when both bytes lie in the same resident page.
Y_FILE_PRIVATE Y_HOT Y_NOINLINE uint16_t
YCPUReadMemoryWordOutsideDirectWindow(YCPUState* cpu, uint32_t raw_address) {
  const YCPUPagedDataWindow* window = &cpu->paged_data_window;
  const uint32_t offset = raw_address - window->start;
  if (offset >= window->size) {
    return YCPUReadMemoryWordFallback(cpu, raw_address);
  }
  const uint32_t page_shift = window->page_shift;
  const uint32_t page = offset >> page_shift;
  if (((offset + 1) >> page_shift) != page) {
    return YCPUReadMemoryWordFallback(cpu, raw_address);
  }
  const uint16_t entry = window->pages[page];
  if (!(entry & Y_CPU_PAGED_DATA_RESIDENT)) {
    return YCPUReadMemoryWordFallback(cpu, raw_address);
  }
  const uint32_t frame = entry & Y_CPU_PAGED_DATA_FRAME_MASK;
  const uint8_t* ptr = &window->frames[((frame - page) << page_shift) + offset];
  return (uint16_t)((((uint16_t)ptr[1]) << 8) | ptr[0]);
}

// Read a word from memory as a uint16_t.
Y_MODULE_PRIVATE uint16_t
YCPUReadRawMemoryWord(YCPUState* cpu, uint32_t raw_address) {
  if (raw_address + 1 < cpu->direct_data_window.end) {
    const uint8_t* ptr = &cpu->direct_data_window.data[raw_address];
    return (uint16_t)((((uint16_t)ptr[1]) << 8) | ptr[0]);
  }
  return YCPUReadMemoryWordOutsideDirectWindow(cpu, raw_address);
}

// Read a byte from memory to a YCPUOperandValue.
Y_MODULE_PRIVATE Y_HOT YCPUOperandValue
YCPUReadMemoryOperandByte(YCPUState* cpu, const YCPUOperandAddress* address) {
  YCPUAddBusCycles(cpu, 1);
  return YCPUReadRawMemoryByte(
      cpu, YCPUToRawAddress(cpu, address->register_index, address->offset));
}

// Slow path for a word read whose 16-bit offset wraps from 0xFFFF to 0x0000
// within its segment.
Y_FILE_PRIVATE Y_NOINLINE YCPUOperandValue
YCPUReadMemoryOperandWordWrapped(YCPUState* cpu, uint8_t segment) {
  const uint8_t low_byte_value =
      YCPUReadRawMemoryByte(cpu, YCPUToRawAddress(cpu, segment, 0xFFFF));
  const uint8_t high_byte_value =
      YCPUReadRawMemoryByte(cpu, YCPUToRawAddress(cpu, segment, 0));
  return (YCPUOperandValue)((((uint16_t)high_byte_value) << 8) |
                            low_byte_value);
}

// Read a word from memory to a YCPUOperandValue.
Y_MODULE_PRIVATE Y_HOT YCPUOperandValue
YCPUReadMemoryOperandWord(YCPUState* cpu, const YCPUOperandAddress* address) {
  YCPUAddBusCycles(cpu, 2);
  // The offset is 16 bits wide and wraps within the segment, so the high byte
  // of a word at offset 0xFFFF comes from offset 0 of the same segment rather
  // than from the paragraph above it.
  const uint8_t segment = address->register_index;
  const uint16_t addr_offset = address->offset;
  if (((uint32_t)addr_offset + 1) >> 16) {
    return YCPUReadMemoryOperandWordWrapped(cpu, segment);
  }
  return YCPUReadRawMemoryWord(
      cpu, YCPUToRawAddress(cpu, segment, addr_offset));
}

// Read a byte at a resolved memory address, charging 1 bus cycle. Checks both
// the direct data window and resident paged frames inline so memory forms do
// not take a second call hop on paged hosts.
Y_FILE_PRIVATE Y_ALWAYS_INLINE uint8_t
YCPUReadMemoryAddressByteInline(YCPUState* cpu, YCPUMemoryAddress address) {
  YCPUAddBusCycles(cpu, 1);
  const uint32_t raw_address =
      YCPUToRawAddress(cpu, address.segment_register_index, address.offset);
  if (raw_address < cpu->direct_data_window.end) {
    return cpu->direct_data_window.data[raw_address];
  }
  const YCPUPagedDataWindow* window = &cpu->paged_data_window;
  const uint32_t offset = raw_address - window->start;
  if (offset >= window->size) {
    return YCPUReadMemoryByteCallback(cpu, raw_address);
  }
  const uint32_t page_shift = window->page_shift;
  const uint32_t page = offset >> page_shift;
  const uint16_t entry = window->pages[page];
  if (!(entry & Y_CPU_PAGED_DATA_RESIDENT)) {
    return YCPUReadMemoryByteCallback(cpu, raw_address);
  }
  const uint32_t frame = entry & Y_CPU_PAGED_DATA_FRAME_MASK;
  return window->frames[((frame - page) << page_shift) + offset];
}

// Read a word at a resolved memory address, charging 2 bus cycles.
Y_FILE_PRIVATE Y_ALWAYS_INLINE uint16_t
YCPUReadMemoryAddressWordInline(YCPUState* cpu, YCPUMemoryAddress address) {
  YCPUAddBusCycles(cpu, 2);
  if (((uint32_t)address.offset + 1) >> 16) {
    return YCPUReadMemoryOperandWordWrapped(
        cpu, address.segment_register_index);
  }
  const uint32_t raw_address =
      YCPUToRawAddress(cpu, address.segment_register_index, address.offset);
  if (raw_address + 1 < cpu->direct_data_window.end) {
    const uint8_t* ptr = &cpu->direct_data_window.data[raw_address];
    return (uint16_t)((((uint16_t)ptr[1]) << 8) | ptr[0]);
  }
  const YCPUPagedDataWindow* window = &cpu->paged_data_window;
  const uint32_t offset = raw_address - window->start;
  if (offset >= window->size) {
    return YCPUReadMemoryWordFallback(cpu, raw_address);
  }
  const uint32_t page_shift = window->page_shift;
  const uint32_t page = offset >> page_shift;
  if (((offset + 1) >> page_shift) != page) {
    return YCPUReadMemoryWordFallback(cpu, raw_address);
  }
  const uint16_t entry = window->pages[page];
  if (!(entry & Y_CPU_PAGED_DATA_RESIDENT)) {
    return YCPUReadMemoryWordFallback(cpu, raw_address);
  }
  const uint32_t frame = entry & Y_CPU_PAGED_DATA_FRAME_MASK;
  const uint8_t* ptr = &window->frames[((frame - page) << page_shift) + offset];
  return (uint16_t)((((uint16_t)ptr[1]) << 8) | ptr[0]);
}

// Read a word at a resolved memory address, charging 2 bus cycles.
Y_MODULE_PRIVATE Y_HOT Y_NOINLINE uint16_t
YCPUReadMemoryAddressWord(YCPUState* cpu, YCPUMemoryAddress address) {
  return YCPUReadMemoryAddressWordInline(cpu, address);
}

// Read a memory operand of the given width to a YCPUOperandValue.
Y_FILE_PRIVATE YCPUOperandValue YCPUReadMemoryOperandValue(
    YCPUState* cpu, const YCPUOperandAddress* address, YCPUWidth width) {
  switch (width) {
    case Y_CPU_BYTE:
      return YCPUReadMemoryOperandByte(cpu, address);
    case Y_CPU_WORD:
      return YCPUReadMemoryOperandWord(cpu, address);
  }
  // Should never reach here, but return a default value to avoid warnings.
  return Y_CPU_UNREACHABLE_OPERAND_VALUE;
}

// Read a byte from a register to a YCPUOperandValue.
Y_MODULE_PRIVATE Y_HOT YCPUOperandValue
YCPUReadRegisterOperandByte(YCPUState* cpu, const YCPUOperandAddress* address) {
  // Truncated to a byte, which is the invariant every consumer widens by
  // doing nothing: AH and the high half of a word register live in the bits
  // this drops.
  return (uint8_t)(cpu->registers[address->register_index] >> address->offset);
}

// Read a word from a register to a YCPUOperandValue.
Y_MODULE_PRIVATE Y_HOT YCPUOperandValue
YCPUReadRegisterOperandWord(YCPUState* cpu, const YCPUOperandAddress* address) {
  return cpu->registers[address->register_index];
}

// Read a register operand of the given width to a YCPUOperandValue.
Y_FILE_PRIVATE YCPUOperandValue YCPUReadRegisterOperandValue(
    YCPUState* cpu, const YCPUOperandAddress* address, YCPUWidth width) {
  switch (width) {
    case Y_CPU_BYTE:
      return YCPUReadRegisterOperandByte(cpu, address);
    case Y_CPU_WORD:
      return YCPUReadRegisterOperandWord(cpu, address);
  }
  // Should never reach here, but return a default value to avoid warnings.
  return Y_CPU_UNREACHABLE_OPERAND_VALUE;
}

// Write a byte through the host's callback when neither data window serves it.
// Out of line for the same reason as YCPUReadMemoryByteCallback().
Y_FILE_PRIVATE Y_NOINLINE void YCPUWriteMemoryByteCallback(
    YCPUState* cpu, uint32_t address, uint8_t value) {
  if (cpu->config.write_memory_byte) {
    cpu->config.write_memory_byte(cpu, address, value);
  }
}

// Write a byte at an address the direct data window does not cover: into its
// frame if the address is paged and its page is resident and dirty, and
// otherwise through the host, which brings the page in and marks it dirty.
//
// Split out of YCPUWriteRawMemoryByte() with Y_NOINLINE for the same reason as
// YCPUReadMemoryByteOutsideDirectWindow().
Y_FILE_PRIVATE Y_HOT Y_NOINLINE void YCPUWriteMemoryByteOutsideDirectWindow(
    YCPUState* cpu, uint32_t address, uint8_t value) {
  const YCPUPagedDataWindow* window = &cpu->paged_data_window;
  const uint32_t offset = address - window->start;
  if (offset >= window->size) {
    YCPUWriteMemoryByteCallback(cpu, address, value);
    return;
  }
  const uint32_t page_shift = window->page_shift;
  const uint32_t page = offset >> page_shift;
  const uint16_t entry = window->pages[page];
  if ((entry & (Y_CPU_PAGED_DATA_RESIDENT | Y_CPU_PAGED_DATA_DIRTY)) !=
      (Y_CPU_PAGED_DATA_RESIDENT | Y_CPU_PAGED_DATA_DIRTY)) {
    YCPUWriteMemoryByteCallback(cpu, address, value);
    return;
  }
  const uint32_t frame = entry & Y_CPU_PAGED_DATA_FRAME_MASK;
  window->frames[((frame - page) << page_shift) + offset] = value;
}

// Slow path for a single-byte write to a code page holding cached decodes.
Y_FILE_PRIVATE Y_NOINLINE void YCPUNotifyMemoryWriteByteSlow(
    YCPUState* cpu, uint32_t page) {
  const uint8_t generation = cpu->code_page_generation[page];
  cpu->did_write_code_page = true;
  if (generation == 0xFF) {
    YCPUInvalidateDecodeCachePage(cpu, page);
    return;
  }
  cpu->code_page_generation[page] = (uint8_t)(generation + 1);
}

// Write a byte as uint8_t to memory.
Y_MODULE_PRIVATE void YCPUWriteRawMemoryByte(
    YCPUState* cpu, uint32_t address, uint8_t value) {
  // Every write the CPU makes comes through here - operands, stack pushes and
  // the interrupt vector alike - which is what lets a host report only the
  // writes it makes some other way.
  const uint32_t code_page =
      (address >> Y_CPU_CODE_PAGE_SHIFT) & (Y_CPU_NUM_CODE_PAGES - 1);
  if (cpu->code_page_generation[code_page] != 0) {
    YCPUNotifyMemoryWriteByteSlow(cpu, code_page);
  }
  if (address < cpu->direct_data_window.end) {
    cpu->direct_data_window.data[address] = value;
    return;
  }
  YCPUWriteMemoryByteOutsideDirectWindow(cpu, address, value);
}

// Write a byte to memory.
Y_MODULE_PRIVATE Y_HOT void YCPUWriteMemoryOperandByte(
    YCPUState* cpu, const YCPUOperandAddress* address, YCPUOperandValue value) {
  YCPUAddBusCycles(cpu, 1);
  YCPUWriteRawMemoryByte(
      cpu, YCPUToRawAddress(cpu, address->register_index, address->offset),
      (uint8_t)value);
}

// Slow path of YCPUNotifyMemoryWriteWord(): handles a write to a code page
// holding cached decodes, or a word straddling a 512-byte code page boundary.
Y_FILE_PRIVATE Y_NOINLINE void YCPUNotifyMemoryWriteWordSlow(
    YCPUState* cpu, uint32_t raw_address) {
  if (((raw_address + 1) << (32 - Y_CPU_CODE_PAGE_SHIFT)) != 0) {
    const uint32_t page =
        (raw_address >> Y_CPU_CODE_PAGE_SHIFT) & (Y_CPU_NUM_CODE_PAGES - 1);
    const uint8_t generation = cpu->code_page_generation[page];
    if (generation == 0) {
      return;
    }
    cpu->did_write_code_page = true;
    if (generation >= 0xFE) {
      YCPUInvalidateDecodeCachePage(cpu, page);
      return;
    }
    cpu->code_page_generation[page] = (uint8_t)(generation + 2);
    return;
  }
  YCPUNotifyMemoryWrite(cpu, raw_address);
  YCPUNotifyMemoryWrite(cpu, raw_address + 1);
}

// Notify the decode cache of a two-byte write at consecutive linear addresses
// raw_address and raw_address + 1, leaving code_page_generation identical to
// two single-byte YCPUNotifyMemoryWrite() calls.
Y_FILE_PRIVATE inline void YCPUNotifyMemoryWriteWord(
    YCPUState* cpu, uint32_t raw_address) {
  const uint32_t page =
      (raw_address >> Y_CPU_CODE_PAGE_SHIFT) & (Y_CPU_NUM_CODE_PAGES - 1);
  if (cpu->code_page_generation[page] == 0 &&
      ((raw_address + 1) << (32 - Y_CPU_CODE_PAGE_SHIFT)) != 0) {
    return;
  }
  YCPUNotifyMemoryWriteWordSlow(cpu, raw_address);
}

// Fallback for a word write that does not fit in a single resident dirty page.
Y_FILE_PRIVATE Y_NOINLINE void YCPUWriteMemoryWordFallback(
    YCPUState* cpu, uint32_t raw_address, uint16_t value) {
  YCPUWriteRawMemoryByte(cpu, raw_address, (uint8_t)value);
  YCPUWriteRawMemoryByte(
      cpu, (raw_address + 1) & Y_CPU_PHYSICAL_ADDRESS_MASK,
      (uint8_t)(value >> 8));
}

// Write a word at an address the direct data window does not cover in one
// lookup when both bytes lie in the same resident dirty page.
Y_FILE_PRIVATE Y_HOT Y_NOINLINE void YCPUWriteMemoryWordOutsideDirectWindow(
    YCPUState* cpu, uint32_t raw_address, uint16_t value) {
  const YCPUPagedDataWindow* window = &cpu->paged_data_window;
  const uint32_t offset = raw_address - window->start;
  if (offset >= window->size) {
    YCPUWriteMemoryWordFallback(cpu, raw_address, value);
    return;
  }
  const uint32_t page_shift = window->page_shift;
  const uint32_t page = offset >> page_shift;
  if (((offset + 1) >> page_shift) != page) {
    YCPUWriteMemoryWordFallback(cpu, raw_address, value);
    return;
  }
  const uint16_t entry = window->pages[page];
  if ((entry & (Y_CPU_PAGED_DATA_RESIDENT | Y_CPU_PAGED_DATA_DIRTY)) !=
      (Y_CPU_PAGED_DATA_RESIDENT | Y_CPU_PAGED_DATA_DIRTY)) {
    YCPUWriteMemoryWordFallback(cpu, raw_address, value);
    return;
  }
  const uint32_t frame = entry & Y_CPU_PAGED_DATA_FRAME_MASK;
  uint8_t* ptr = &window->frames[((frame - page) << page_shift) + offset];
  ptr[0] = (uint8_t)value;
  ptr[1] = (uint8_t)(value >> 8);
  YCPUNotifyMemoryWriteWord(cpu, raw_address);
}

// Slow path for a word write whose 16-bit offset wraps from 0xFFFF to 0x0000
// within its segment.
Y_FILE_PRIVATE Y_NOINLINE void YCPUWriteMemoryOperandWordWrapped(
    YCPUState* cpu, uint8_t segment, YCPUOperandValue value) {
  YCPUWriteRawMemoryByte(
      cpu, YCPUToRawAddress(cpu, segment, 0xFFFF), (uint8_t)value);
  YCPUWriteRawMemoryByte(
      cpu, YCPUToRawAddress(cpu, segment, 0), (uint8_t)(value >> 8));
}

// Write a word to memory.
Y_MODULE_PRIVATE Y_HOT void YCPUWriteMemoryOperandWord(
    YCPUState* cpu, const YCPUOperandAddress* address, YCPUOperandValue value) {
  YCPUAddBusCycles(cpu, 2);
  // See YCPUReadMemoryOperandWord() for why the high byte's offset wraps within
  // the segment.
  const uint8_t segment = address->register_index;
  const uint16_t addr_offset = address->offset;
  if (((uint32_t)addr_offset + 1) >> 16) {
    YCPUWriteMemoryOperandWordWrapped(cpu, segment, value);
    return;
  }
  const uint32_t raw_address = YCPUToRawAddress(cpu, segment, addr_offset);
  if (raw_address + 1 < cpu->direct_data_window.end) {
    uint8_t* ptr = &cpu->direct_data_window.data[raw_address];
    ptr[0] = (uint8_t)value;
    ptr[1] = (uint8_t)(value >> 8);
    YCPUNotifyMemoryWriteWord(cpu, raw_address);
    return;
  }
  YCPUWriteMemoryWordOutsideDirectWindow(cpu, raw_address, value);
}

// Write a byte at a resolved memory address, charging 1 bus cycle.
Y_FILE_PRIVATE Y_ALWAYS_INLINE void YCPUWriteMemoryAddressByteInline(
    YCPUState* cpu, YCPUMemoryAddress address, uint8_t value) {
  YCPUAddBusCycles(cpu, 1);
  const uint32_t raw_address =
      YCPUToRawAddress(cpu, address.segment_register_index, address.offset);
  const uint32_t code_page =
      (raw_address >> Y_CPU_CODE_PAGE_SHIFT) & (Y_CPU_NUM_CODE_PAGES - 1);
  if (cpu->code_page_generation[code_page] != 0) {
    YCPUNotifyMemoryWriteByteSlow(cpu, code_page);
  }
  if (raw_address < cpu->direct_data_window.end) {
    cpu->direct_data_window.data[raw_address] = value;
    return;
  }
  const YCPUPagedDataWindow* window = &cpu->paged_data_window;
  const uint32_t offset = raw_address - window->start;
  if (offset >= window->size) {
    YCPUWriteMemoryByteCallback(cpu, raw_address, value);
    return;
  }
  const uint32_t page_shift = window->page_shift;
  const uint32_t page = offset >> page_shift;
  const uint16_t entry = window->pages[page];
  if ((entry & (Y_CPU_PAGED_DATA_RESIDENT | Y_CPU_PAGED_DATA_DIRTY)) !=
      (Y_CPU_PAGED_DATA_RESIDENT | Y_CPU_PAGED_DATA_DIRTY)) {
    YCPUWriteMemoryByteCallback(cpu, raw_address, value);
    return;
  }
  const uint32_t frame = entry & Y_CPU_PAGED_DATA_FRAME_MASK;
  window->frames[((frame - page) << page_shift) + offset] = value;
}

// Write a word at a resolved memory address, charging 2 bus cycles.
Y_FILE_PRIVATE Y_ALWAYS_INLINE void YCPUWriteMemoryAddressWordInline(
    YCPUState* cpu, YCPUMemoryAddress address, uint16_t value) {
  YCPUAddBusCycles(cpu, 2);
  if (((uint32_t)address.offset + 1) >> 16) {
    YCPUWriteMemoryOperandWordWrapped(
        cpu, address.segment_register_index, value);
    return;
  }
  const uint32_t raw_address =
      YCPUToRawAddress(cpu, address.segment_register_index, address.offset);
  if (raw_address + 1 < cpu->direct_data_window.end) {
    uint8_t* ptr = &cpu->direct_data_window.data[raw_address];
    ptr[0] = (uint8_t)value;
    ptr[1] = (uint8_t)(value >> 8);
    YCPUNotifyMemoryWriteWord(cpu, raw_address);
    return;
  }
  const YCPUPagedDataWindow* window = &cpu->paged_data_window;
  const uint32_t offset = raw_address - window->start;
  if (offset >= window->size) {
    YCPUWriteMemoryWordFallback(cpu, raw_address, value);
    return;
  }
  const uint32_t page_shift = window->page_shift;
  const uint32_t page = offset >> page_shift;
  if (((offset + 1) >> page_shift) != page) {
    YCPUWriteMemoryWordFallback(cpu, raw_address, value);
    return;
  }
  const uint16_t entry = window->pages[page];
  if ((entry & (Y_CPU_PAGED_DATA_RESIDENT | Y_CPU_PAGED_DATA_DIRTY)) !=
      (Y_CPU_PAGED_DATA_RESIDENT | Y_CPU_PAGED_DATA_DIRTY)) {
    YCPUWriteMemoryWordFallback(cpu, raw_address, value);
    return;
  }
  const uint32_t frame = entry & Y_CPU_PAGED_DATA_FRAME_MASK;
  uint8_t* ptr = &window->frames[((frame - page) << page_shift) + offset];
  ptr[0] = (uint8_t)value;
  ptr[1] = (uint8_t)(value >> 8);
  YCPUNotifyMemoryWriteWord(cpu, raw_address);
}

// Write a word at a resolved memory address, charging 2 bus cycles.
Y_MODULE_PRIVATE Y_HOT Y_NOINLINE void YCPUWriteMemoryAddressWord(
    YCPUState* cpu, YCPUMemoryAddress address, uint16_t value) {
  YCPUWriteMemoryAddressWordInline(cpu, address, value);
}

// Write a memory operand of the given width.
Y_FILE_PRIVATE void YCPUWriteMemoryOperand(
    YCPUState* cpu, const YCPUOperandAddress* address, YCPUOperandValue value,
    YCPUWidth width) {
  switch (width) {
    case Y_CPU_BYTE:
      YCPUWriteMemoryOperandByte(cpu, address, value);
      return;
    case Y_CPU_WORD:
      YCPUWriteMemoryOperandWord(cpu, address, value);
      return;
  }
  // Should never reach here. Writing nothing is the safe default.
}

// Write a byte to a register.
Y_MODULE_PRIVATE Y_HOT void YCPUWriteRegisterOperandByte(
    YCPUState* cpu, const YCPUOperandAddress* address, YCPUOperandValue value) {
  const uint16_t updated_byte = ((uint16_t)(uint8_t)value) << address->offset;
  const uint16_t other_byte = cpu->registers[address->register_index] &
                              (((uint16_t)0xFF) << (8 - address->offset));
  cpu->registers[address->register_index] = other_byte | updated_byte;
}

// Write a word to a register.
Y_MODULE_PRIVATE Y_HOT void YCPUWriteRegisterOperandWord(
    YCPUState* cpu, const YCPUOperandAddress* address, YCPUOperandValue value) {
  cpu->registers[address->register_index] = value;
}

// Write a register operand of the given width.
Y_FILE_PRIVATE void YCPUWriteRegisterOperand(
    YCPUState* cpu, const YCPUOperandAddress* address, YCPUOperandValue value,
    YCPUWidth width) {
  switch (width) {
    case Y_CPU_BYTE:
      YCPUWriteRegisterOperandByte(cpu, address, value);
      return;
    case Y_CPU_WORD:
      YCPUWriteRegisterOperandWord(cpu, address, value);
      return;
  }
  // Should never reach here. Writing nothing is the safe default.
}

// Add an 8-bit signed relative offset to a 16-bit unsigned base address.
Y_MODULE_PRIVATE uint16_t
YCPUAddSignedOffsetByte(uint16_t base, uint8_t raw_offset) {
  // Sign-extend the offset to 32 bits
  int32_t signed_offset = (int32_t)((int8_t)raw_offset);
  // Zero-extend base to 32 bits
  int32_t signed_base = (int32_t)base;
  // Add the two 32-bit signed values then truncate back down to 16-bit unsigned
  return (uint16_t)(signed_base + signed_offset);
}

// Add a 16-bit signed relative offset to a 16-bit unsigned base address.
Y_MODULE_PRIVATE uint16_t
YCPUAddSignedOffsetWord(uint16_t base, uint16_t raw_offset) {
  // Sign-extend the offset to 32 bits
  int32_t signed_offset = (int32_t)((int16_t)raw_offset);
  // Zero-extend base to 32 bits
  int32_t signed_base = (int32_t)base;
  // Add the two 32-bit signed values then truncate back down to 16-bit unsigned
  return (uint16_t)(signed_base + signed_offset);
}

// Get the register operand for a byte instruction based on the ModR/M byte's
// reg or R/M field.
Y_MODULE_PRIVATE Y_HOT YCPURegisterAddress
YCPUGetRegisterAddressByte(Y_UNUSED YCPUState* cpu, uint8_t reg_or_rm) {
  YCPURegisterAddress address;
  if (reg_or_rm < 4) {
    // AL, CL, DL, BL
    address.register_index = reg_or_rm;
    address.byte_offset = 0;
  } else {
    // AH, CH, DH, BH
    address.register_index = reg_or_rm - 4;
    address.byte_offset = 8;
  }
  return address;
}

// Get the register operand for a word instruction based on the ModR/M byte's
// reg or R/M field.
Y_MODULE_PRIVATE YCPURegisterAddress
YCPUGetRegisterAddressWord(Y_UNUSED YCPUState* cpu, uint8_t reg_or_rm) {
  const YCPURegisterAddress address = {
      .register_index = reg_or_rm, .byte_offset = 0};
  return address;
}

// Get the register operand of the given width from the ModR/M byte's reg or
// R/M field.
Y_FILE_PRIVATE YCPURegisterAddress
YCPUGetRegisterAddress(YCPUState* cpu, uint8_t reg_or_rm, YCPUWidth width) {
  switch (width) {
    case Y_CPU_BYTE:
      return YCPUGetRegisterAddressByte(cpu, reg_or_rm);
    case Y_CPU_WORD:
      return YCPUGetRegisterAddressWord(cpu, reg_or_rm);
  }
  // Should never reach here. AL is in range for both widths, so a caller that
  // somehow got here names a real register rather than running off the array.
  const YCPURegisterAddress fallback = {
      .register_index = Y_CPU_AX, .byte_offset = 0};
  return fallback;
}

// Replace a segment register index with whatever the instruction's segment
// override prefix names, if it carries one.
Y_MODULE_PRIVATE void YCPUApplySegmentOverride(
    const YCPUInstruction* instruction, uint8_t* segment_register_index) {
  const uint8_t segment_override =
      YCPUGetInstructionSegmentOverride(instruction);
  if (segment_override != Y_CPU_NO_SEGMENT_OVERRIDE) {
    *segment_register_index = segment_override;
  }
}

// Compute the memory address for an instruction.
Y_FILE_PRIVATE Y_ALWAYS_INLINE YCPUMemoryAddress
YCPUComputeMemoryOperandAddress(
    YCPUState* cpu, const YCPUInstruction* instruction) {
  YCPUMemoryAddress address;
  uint8_t mod = instruction->mod_rm.mod;
  uint8_t rm = instruction->mod_rm.rm;
  switch (rm) {
    case 0:  // [BX + SI]
      address.offset = cpu->registers[Y_CPU_BX] + cpu->registers[Y_CPU_SI];
      address.segment_register_index = Y_CPU_DS;
      break;
    case 1:  // [BX + DI]
      address.offset = cpu->registers[Y_CPU_BX] + cpu->registers[Y_CPU_DI];
      address.segment_register_index = Y_CPU_DS;
      break;
    case 2:  // [BP + SI]
      address.offset = cpu->registers[Y_CPU_BP] + cpu->registers[Y_CPU_SI];
      address.segment_register_index = Y_CPU_SS;
      break;
    case 3:  // [BP + DI]
      address.offset = cpu->registers[Y_CPU_BP] + cpu->registers[Y_CPU_DI];
      address.segment_register_index = Y_CPU_SS;
      break;
    case 4:  // [SI]
      address.offset = cpu->registers[Y_CPU_SI];
      address.segment_register_index = Y_CPU_DS;
      break;
    case 5:  // [DI]
      address.offset = cpu->registers[Y_CPU_DI];
      address.segment_register_index = Y_CPU_DS;
      break;
    case 6:
      if (mod == 0) {
        // Direct memory address with 16-bit displacement
        address.offset = 0;
        address.segment_register_index = Y_CPU_DS;
      } else {
        // [BP]
        address.offset = cpu->registers[Y_CPU_BP];
        address.segment_register_index = Y_CPU_SS;
      }
      break;
    case 7:  // [BX]
      address.offset = cpu->registers[Y_CPU_BX];
      address.segment_register_index = Y_CPU_DS;
      break;
    default:
      // Not possible as RM field is 3 bits (0-7).
      address.offset = 0xFFFF;
      address.segment_register_index = Y_CPU_DS;  // Invalid RM field
      break;
  }

  // Apply segment override prefixes if present
  YCPUApplySegmentOverride(instruction, &address.segment_register_index);

  // Add the displacement, which the decoder already sign-extended to 16 bits
  // (or set to 0 when the addressing mode carries none).
  address.offset = (uint16_t)(address.offset + instruction->displacement);

  return address;
}

Y_MODULE_PRIVATE Y_HOT Y_NOIPA YCPUMemoryAddress YCPUGetMemoryOperandAddress(
    YCPUState* cpu, const YCPUInstruction* instruction) {
  return YCPUComputeMemoryOperandAddress(cpu, instruction);
}

Y_MODULE_PRIVATE Y_HOT Y_NOIPA uint8_t YCPUReadEffectiveMemoryByte(
    YCPUState* cpu, const YCPUInstruction* instruction) {
  return YCPUReadMemoryAddressByteInline(
      cpu, YCPUComputeMemoryOperandAddress(cpu, instruction));
}

Y_MODULE_PRIVATE Y_HOT Y_NOIPA uint16_t YCPUReadEffectiveMemoryWord(
    YCPUState* cpu, const YCPUInstruction* instruction) {
  return YCPUReadMemoryAddressWordInline(
      cpu, YCPUComputeMemoryOperandAddress(cpu, instruction));
}

Y_MODULE_PRIVATE Y_HOT Y_NOIPA void YCPUWriteEffectiveMemoryByte(
    YCPUState* cpu, const YCPUInstruction* instruction, uint8_t value) {
  YCPUWriteMemoryAddressByteInline(
      cpu, YCPUComputeMemoryOperandAddress(cpu, instruction), value);
}

Y_MODULE_PRIVATE Y_HOT Y_NOIPA void YCPUWriteEffectiveMemoryWord(
    YCPUState* cpu, const YCPUInstruction* instruction, uint16_t value) {
  YCPUWriteMemoryAddressWordInline(
      cpu, YCPUComputeMemoryOperandAddress(cpu, instruction), value);
}

// Get a register or memory operand address based on the ModR/M byte and
// displacement, without reading the value currently there.
//
// An instruction that overwrites its destination completely - as opposed to a
// read-modify-write - resolves the address with this and stores through
// YCPUWriteOperandAddress(). Reading the destination on the way is not free: it
// charges the bus cycles of a memory access the 8088 never performs.
//
// Always inlined. With more than one caller, -Os and -O2 emit it out of line,
// which puts a call and its register shuffling on the hottest path in the
// emulator - 3.6% at -O2.
Y_MODULE_PRIVATE Y_ALWAYS_INLINE YCPUOperandAddress
YCPUGetRegisterOrMemoryOperandAddress(const YCPUInstructionContext* ctx) {
  YCPUState* cpu = ctx->cpu;
  const YCPUInstruction* instruction = ctx->instruction;
  YCPUOperandAddress address;
  uint8_t mod = instruction->mod_rm.mod;
  uint8_t rm = instruction->mod_rm.rm;
  if (mod == 3) {
    // Register operand
    const YCPURegisterAddress register_address =
        YCPUGetRegisterAddress(cpu, rm, ctx->metadata->width);
    address.type = Y_CPU_OPERAND_ADDRESS_TYPE_REGISTER;
    address.register_index = register_address.register_index;
    address.offset = register_address.byte_offset;
  } else {
    // Memory operand
    const YCPUMemoryAddress memory_address =
        YCPUGetMemoryOperandAddress(cpu, instruction);
    address.type = Y_CPU_OPERAND_ADDRESS_TYPE_MEMORY;
    address.register_index = (uint8_t)memory_address.segment_register_index;
    address.offset = memory_address.offset;
  }
  return address;
}

// Read an 8-bit immediate value.
Y_MODULE_PRIVATE Y_HOT YCPUOperandValue
YCPUReadImmediateOperandByte(const YCPUInstruction* instruction) {
  return (uint8_t)instruction->immediate;
}

// Read a 16-bit immediate value.
Y_MODULE_PRIVATE Y_HOT YCPUOperandValue
YCPUReadImmediateOperandWord(const YCPUInstruction* instruction) {
  return instruction->immediate;
}

// Read an immediate value of the given width.
Y_FILE_PRIVATE YCPUOperandValue
YCPUReadImmediateOperand(const YCPUInstruction* instruction, YCPUWidth width) {
  switch (width) {
    case Y_CPU_BYTE:
      return YCPUReadImmediateOperandByte(instruction);
    case Y_CPU_WORD:
      return YCPUReadImmediateOperandWord(instruction);
  }
  // Should never reach here, but return a default value to avoid warnings.
  return Y_CPU_UNREACHABLE_OPERAND_VALUE;
}

// Read a value from an operand address.
//
// Always inlined. Left to itself GCC emits this out of line, in flash, and
// puts a veneer and an XIP fetch on every operand read - 5.4% at -O3.
Y_MODULE_PRIVATE Y_ALWAYS_INLINE YCPUOperandValue YCPUReadOperandValue(
    const YCPUInstructionContext* ctx, const YCPUOperandAddress* address) {
  // Not a switch, unlike the width dispatch it calls into.
  // YCPUOperandAddressType is a plain enum field rather than a bitfield, so
  // most of the values it can hold are ones the enum does not name and the
  // compiler cannot prove a switch's default arm unreachable: the memory path,
  // which is the common one, ends up paying an extra compare and branch for a
  // case that cannot happen. YCPUWidth is a one-bit bitfield, which has no
  // unnamed value to represent, so there the default arm disappears from the
  // output entirely. Switching this one too costs 1.06% at -O3.
  //
  // Narrowing type to a one-bit bitfield to make the switch free was measured
  // and is worse still - YCPUGetRegisterOrMemoryOperandAddress() writes this
  // field for every operand, and a write to a bitfield is a read-modify-write.
  // Widening YCPUOpcodeMetadata.width to a byte would likewise put the width
  // switches in this same position; see core/src/cpu/AGENTS.md before doing
  // either.
  const YCPUWidth width = ctx->metadata->width;
  if (address->type == Y_CPU_OPERAND_ADDRESS_TYPE_REGISTER) {
    return YCPUReadRegisterOperandValue(ctx->cpu, address, width);
  }
  return YCPUReadMemoryOperandValue(ctx->cpu, address, width);
}

// Get a register or memory operand for an instruction based on the ModR/M
// byte and displacement.
Y_MODULE_PRIVATE Y_HOT void YCPUReadRegisterOrMemoryOperand(
    const YCPUInstructionContext* ctx, YCPUOperand* operand) {
  operand->address = YCPUGetRegisterOrMemoryOperandAddress(ctx);
  operand->value = YCPUReadOperandValue(ctx, &operand->address);
}

// Get a register operand for an instruction.
Y_MODULE_PRIVATE Y_HOT void YCPUReadRegisterOperandForRegisterIndex(
    const YCPUInstructionContext* ctx, YCPURegisterIndex register_index,
    YCPUOperand* operand) {
  const YCPUWidth width = ctx->metadata->width;
  // Do not fold these into an initializer: C would zero the whole struct
  // before a single field of it is written.
  operand->address.type = Y_CPU_OPERAND_ADDRESS_TYPE_REGISTER;
  const YCPURegisterAddress register_address =
      YCPUGetRegisterAddress(ctx->cpu, register_index, width);
  operand->address.register_index = register_address.register_index;
  operand->address.offset = register_address.byte_offset;
  operand->value = YCPUReadOperandValue(ctx, &operand->address);
}

// Get a register operand for an instruction from the REG field of the Mod/RM
// byte.
Y_MODULE_PRIVATE void YCPUReadRegisterOperand(
    const YCPUInstructionContext* ctx, YCPUOperand* operand) {
  YCPUReadRegisterOperandForRegisterIndex(
      ctx, (YCPURegisterIndex)ctx->instruction->mod_rm.reg, operand);
}

// Get a segment register operand for an instruction from the REG field of the
// Mod/RM byte.
Y_MODULE_PRIVATE void YCPUReadSegmentRegisterOperand(
    const YCPUInstructionContext* ctx, YCPUOperand* operand) {
  // The segment register field is only two bits wide. The 8086/8088 does not
  // decode the third bit at all, so REG 4 through 7 name the same four
  // registers over again - which is what makes 0x8C and 0x8E accept every REG
  // value. Masking it also keeps the index inside the register array, which
  // REG 4 and above would otherwise run past the end of.
  YCPUReadRegisterOperandForRegisterIndex(
      ctx,
      (YCPURegisterIndex)(Y_CPU_ES + (ctx->instruction->mod_rm.reg & 0x03)),
      operand);
}

// Write a value to a register or memory operand address.
Y_MODULE_PRIVATE Y_HOT void YCPUWriteOperandAddress(
    const YCPUInstructionContext* ctx, const YCPUOperandAddress* address,
    uint32_t raw_value) {
  const YCPUWidth width = ctx->metadata->width;
  const YCPUOperandValue value = YCPUToOperandValue(width, raw_value);
  // See YCPUReadOperandValue() for why this one is not a switch.
  if (address->type == Y_CPU_OPERAND_ADDRESS_TYPE_REGISTER) {
    YCPUWriteRegisterOperand(ctx->cpu, address, value, width);
  } else {
    YCPUWriteMemoryOperand(ctx->cpu, address, value, width);
  }
}

// Write a value to a register or memory operand.
Y_MODULE_PRIVATE void YCPUWriteOperand(
    const YCPUInstructionContext* ctx, const YCPUOperand* operand,
    uint32_t raw_value) {
  YCPUWriteOperandAddress(ctx, &operand->address, raw_value);
}

// Read an immediate value from the instruction.
Y_MODULE_PRIVATE YCPUOperandValue
YCPUReadImmediate(const YCPUInstructionContext* ctx) {
  return YCPUReadImmediateOperand(ctx->instruction, ctx->metadata->width);
}
