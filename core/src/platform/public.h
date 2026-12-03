// Public interface for the Platform module.
#ifndef YAX86_PLATFORM_PUBLIC_H
#define YAX86_PLATFORM_PUBLIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef YAX86_PLATFORM_BUNDLE_H
#include "../util/log.h"
#include "../util/static_vector.h"
#endif  // YAX86_PLATFORM_BUNDLE_H

enum {
  // Log module ID for the Platform.
  Y_PLATFORM_LOG_MODULE_ID = 0,
};

// Log module for the Platform.
Y_PUBLIC_HEADER const YLogModule YPlatformLogModule = {
    .id = Y_PLATFORM_LOG_MODULE_ID,
    .name = "platform",
};

#include "cpu.h"
#include "dma.h"
#include "fdc.h"
#include "hdc.h"
#include "keyboard.h"
#include "pic.h"
#include "pit.h"
#include "ppi.h"
#include "video.h"

struct YPlatformState;

// ============================================================================
// Memory mapping
// ============================================================================

// Type ID of a memory map entry.
typedef uint8_t YPlatformMemoryMapEntryType;

enum {
  // Conventional memory held in YPlatformConfig.direct_memory, from 0x00000 up
  // to direct_memory_size. At most 640KB, so it ends by 0x9FFFF.
  Y_PLATFORM_MEMORY_MAP_ENTRY_CONVENTIONAL = 0,
  // BIOS ROM - mapped to 0xF0000 to 0xFFFFF (64KB).
  Y_PLATFORM_MEMORY_MAP_ENTRY_BIOS_ROM = 0x01,
  // HDC option ROM - mapped starting at 0xC8000.
  Y_PLATFORM_MEMORY_MAP_ENTRY_HDC_OPTION_ROM = 0x0C,
  // FDC option ROM - mapped at 0xCC000-0xCCFFF (direct read) and
  // 0xCD000-0xCDFFF (with the 64-byte configuration block at 0x1FC0).
  Y_PLATFORM_MEMORY_MAP_ENTRY_FDC_OPTION_ROM = 0x0D,
  Y_PLATFORM_MEMORY_MAP_ENTRY_FDC_OPTION_ROM_CONFIG = 0x0E,
  // Paged conventional memory: the part above direct_memory_size, when
  // YPlatformConfig.paged_memory is set.
  Y_PLATFORM_MEMORY_MAP_ENTRY_PAGED_MEMORY = 0x02,
  // Video RAM - mapped to 0xB0000 (MDA) or 0xB8000 (CGA).
  Y_PLATFORM_MEMORY_MAP_ENTRY_VRAM = 0x10,

  // Maximum number of memory map entries.
  Y_PLATFORM_MAX_MEMORY_MAP_ENTRIES = 16,

  // How many decoded instructions the CPU keeps in its block pool: 512 slots
  // (12KB) plus a 1,024-entry address index (2KB). Fits both RP2040 and RP2350
  // without taking SRAM from paging frames. See src/cpu/AGENTS.md.
  Y_PLATFORM_DECODE_CACHE_NUM_ENTRIES = 512,
  Y_PLATFORM_DECODE_CACHE_INDEX_NUM_ENTRIES =
          Y_PLATFORM_DECODE_CACHE_NUM_ENTRIES *
      Y_CPU_DECODE_CACHE_INDEX_ENTRIES_PER_SLOT,

  // The memory map is indexed by page so that a lookup is a load rather than a
  // walk. 4KB pages over the 8086's 1MB address space, which is 256 bytes of
  // index - small enough to keep in the platform state, and coarse enough that
  // every region the machine registers is page aligned.
  Y_PLATFORM_MEMORY_PAGE_SHIFT = 12,
  Y_PLATFORM_MEMORY_PAGE_SIZE = 1 << Y_PLATFORM_MEMORY_PAGE_SHIFT,
  Y_PLATFORM_MEMORY_ADDRESS_SPACE_SIZE = 0x100000,
  Y_PLATFORM_NUM_MEMORY_PAGES = Y_PLATFORM_MEMORY_ADDRESS_SPACE_SIZE >>
      Y_PLATFORM_MEMORY_PAGE_SHIFT,
  // A page no entry covers.
  Y_PLATFORM_MEMORY_PAGE_UNMAPPED = 0xFF,
  // A page more than one entry has a share of, which has to be resolved by
  // address. Nothing registers such a region today - every one of them is page
  // aligned - but the index must not quietly answer the wrong entry if one
  // ever does. Note that this is never the answer for an address above the
  // address space: no entry may reach one, so it is unmapped instead.
  Y_PLATFORM_MEMORY_PAGE_STRADDLED = 0xFE,

  // Maximum size of conventional memory in bytes, direct and paged together.
  Y_PLATFORM_MAX_CONVENTIONAL_MEMORY_SIZE = 640 * 1024,
  // Minimum size of conventional memory in bytes, direct and paged together.
  Y_PLATFORM_MIN_CONVENTIONAL_MEMORY_SIZE = 64 * 1024,
};

enum {
  // The largest page_shift, 4KB pages: the memory map indexes regions in 4KB
  // pages, and a larger paged page would span two of them.
  Y_PLATFORM_MAX_PAGED_MEMORY_PAGE_SHIFT = Y_PLATFORM_MEMORY_PAGE_SHIFT,
};

// Paged memory as a host gives it to the platform. Pages, frames, the page
// table and its bits (Y_CPU_PAGED_DATA_*) are described above
// Y_CPU_PAGED_DATA_RESIDENT. The platform hands pages, frames and page_shift
// to the CPU. What this adds is page_fault_fn, the host's handler for every
// access the CPU cannot make in a frame.
//
// A frame may be handed to another page only inside page_fault_fn.
// Instruction fetch holds a pointer into one frame, and the platform drops it
// whenever page_fault_fn returns. Reassigning a frame anywhere else needs a
// call to YPlatformUpdateAfterMemoryMapChange() afterwards. Clearing bits
// outside page_fault_fn needs nothing, because the next access the entry
// refuses comes to page_fault_fn.
typedef struct YPlatformPagedMemory {
  // The host's own data, for page_fault_fn to use.
  void* context;
  // The region's size in bytes, a whole number of pages.
  uint32_t size;
  // log2 of the page size: a page, and a frame, is 1 << page_shift bytes. At
  // most Y_PLATFORM_MAX_PAGED_MEMORY_PAGE_SHIFT.
  uint8_t page_shift;
  // The page table: size >> page_shift entries, entry i for page i.
  uint16_t* pages;
  // The frames: frame n is the 1 << page_shift bytes starting
  // n << page_shift bytes in.
  uint8_t* frames;
  // The host's page fault handler. Required.
  //
  // When it is called: on a read of a byte in a page whose entry lacks
  // RESIDENT, or a write to a byte in a page whose entry lacks RESIDENT or
  // DIRTY. The access can be the CPU's data access or instruction fetch, a DMA
  // transfer, or a host call to YPlatformReadMemoryByte() or
  // YPlatformWriteMemoryByte(). It is called once per such access, before the
  // access is made, and emulation waits for it to return.
  //
  // Parameters:
  //   - memory: this YPlatformPagedMemory, for context.
  //   - page: the page's index in pages, counted from the start of the
  //     region, not a guest address. Its first byte is at guest address
  //     direct_memory_size + (page << page_shift).
  //   - is_write: true for a write, false for a read or an instruction fetch.
  //
  // What it must do: set pages[page] so that it allows the access, that is
  // RESIDENT, plus DIRTY if is_write is true. Typically that means choosing a
  // frame, writing back the page already in it if that one is DIRTY, loading
  // this page into it and setting this page's entry. A page that is still in
  // its frame, with RESIDENT cleared to sample use, needs only RESIDENT set
  // again. The access then proceeds in the frame. If the entry still refuses
  // it, the read gives 0xFF and the write is dropped, as for unmapped memory.
  void (*page_fault_fn)(
      struct YPlatformPagedMemory* memory, uint32_t page, bool is_write);
} YPlatformPagedMemory;

// A memory map entry for a region in logical address space. Memory regions
// should not overlap.
typedef struct YPlatformMemoryMapEntry {
  // Custom data passed through to callbacks.
  void* context;

  // The memory map entry type, such as
  // Y_PLATFORM_MEMORY_MAP_ENTRY_CONVENTIONAL.
  YPlatformMemoryMapEntryType entry_type;
  // Start address of the memory region.
  uint32_t start;
  // Inclusive end address of the memory region.
  uint32_t end;

  // Direct pointer to the bytes backing this region, covering [start, end].
  //
  // Most regions are plain storage - RAM, and ROM images the caller already
  // holds in an array - and reading them through a callback costs an indirect
  // call per byte for no benefit. When these are set, accesses go straight to
  // the buffer and the callbacks below are not consulted.
  //
  // The buffer must remain valid, and must not move, for the lifetime of the
  // platform. A region whose accesses do something other than load or store a
  // value must leave the corresponding pointer NULL and supply a callback
  // instead. The two are independent: a region may serve reads directly while
  // routing writes through write_byte_fn, which is what an adapter that has
  // to notice writes - to track which parts of a framebuffer are dirty, say -
  // would want.
  //
  // read_data and write_data are separate pointers, rather than one pointer
  // plus a read/write/both flag, so that a read-only region can point at a
  // genuinely const array - the BIOS and option ROM images are compiled in as
  // const uint8_t[] - instead of casting away const to fit a single
  // non-const field. That keeps "this region cannot be written" a property
  // the compiler checks at the assignment into write_data, rather than a
  // runtime flag that a bug could get past; on a target where ROM is XIP
  // flash, writing through it faults rather than silently doing nothing.
  const uint8_t* read_data;
  // Direct pointer for writes. NULL for a read-only region such as a ROM,
  // whose writes are discarded.
  uint8_t* write_data;

  // Callback to read a byte from the memory map entry, where address is
  // relative to the start of the entry. Ignored if read_data is set.
  uint8_t (*read_byte_fn)(
      struct YPlatformMemoryMapEntry* entry, uint32_t relative_address);
  // Callback to write a byte to memory, where address is relative to the start
  // address. Ignored if write_data is set.
  void (*write_byte_fn)(
      struct YPlatformMemoryMapEntry* entry, uint32_t relative_address,
      uint8_t value);

  // Paged memory, as described at YPlatformPagedMemory, for a region with no
  // direct pointers or callbacks. Its size must be exactly end - start + 1.
  YPlatformPagedMemory* paged_memory;
} YPlatformMemoryMapEntry;

// Register a memory map entry in the platform state. Returns true if the entry
// was successfully registered, or false if:
//   - The entry's memory region does not lie within the address space.
//   - There already exists a memory map entry with the same type.
//   - The new entry's memory region overlaps with an existing entry.
//   - The number of memory map entries would exceed
//   Y_PLATFORM_MAX_MEMORY_MAP_ENTRIES.
//
// This does not tell the CPU that the map has changed. Follow a registration,
// or a run of them, with YPlatformUpdateAfterMemoryMapChange(). Skipping it
// leaves the CPU free to reuse a decoded instruction it took from an address
// that was unmapped at the time and so read as open bus - which no page
// generation catches, because nothing was written. YPlatformInit() registers
// every region the machine has and updates once at the end.
Y_PUBLIC bool YPlatformRegisterMemoryMapEntry(
    struct YPlatformState* platform, const YPlatformMemoryMapEntry* entry);
// Discard what the CPU derives from the memory map: its instruction fetch
// window, its direct data window and its decode cache.
Y_PUBLIC void YPlatformUpdateAfterMemoryMapChange(
    struct YPlatformState* platform);
// Look up the memory map entry corresponding to an address. Returns NULL if the
// address is not mapped to a known memory map entry.
Y_PUBLIC YPlatformMemoryMapEntry* YPlatformGetMemoryMapEntryForAddress(
    struct YPlatformState* platform, uint32_t address);
// Look up a memory map entry by type. Returns NULL if no entry found with the
// specified type.
Y_PUBLIC YPlatformMemoryMapEntry* YPlatformGetMemoryMapEntryByType(
    struct YPlatformState* platform, YPlatformMemoryMapEntryType entry_type);

// Read a byte from a logical memory address, either directly from the
// corresponding memory map entry's read_data buffer or via its read_byte_fn
// callback.
//
// On the 8086, accessing an invalid memory address will yield garbage data
// rather than causing a page fault. This interface mirrors that behavior.
Y_PUBLIC uint8_t
YPlatformReadMemoryByte(struct YPlatformState* platform, uint32_t address);
// Read a word from a logical memory address, either directly from the
// corresponding memory map entry's read_data buffer or via its read_byte_fn
// callback.
Y_PUBLIC uint16_t
YPlatformReadMemoryWord(struct YPlatformState* platform, uint32_t address);
// Write a byte to a logical memory address, either directly to the
// corresponding memory map entry's write_data buffer or via its
// write_byte_fn callback.
//
// On the 8086, accessing an invalid memory address will yield garbage data
// rather than causing a page fault. This interface mirrors that behavior.
Y_PUBLIC void YPlatformWriteMemoryByte(
    struct YPlatformState* platform, uint32_t address, uint8_t value);

// ============================================================================
// I/O port mapping
// ============================================================================

// Type ID of an I/O port map entry.
typedef uint16_t YPlatformPortMapEntryType;

enum {
  // Maximum number of I/O port mapping entries.
  Y_PLATFORM_MAX_PORT_MAP_ENTRIES = 16,
  // I/O port map entry for the master PIC (ports 0x20-0x21).
  Y_PLATFORM_PORT_MAP_ENTRY_PIC = 0x20,
  // I/O port map entry for the PIT (ports 0x40-0x43).
  Y_PLATFORM_PORT_MAP_ENTRY_PIT = 0x40,
  // I/O port map entry for the PPI (ports 0x60-0x63).
  Y_PLATFORM_PORT_MAP_ENTRY_PPI = 0x60,
  // I/O port map entry for the video adapter (ports 0x3B0-0x3BF or
  // 0x3D0-0x3DF).
  Y_PLATFORM_PORT_MAP_ENTRY_VIDEO = 0x10,
  // I/O port map entry for the FDC (ports 0x3F0-0x3F7).
  Y_PLATFORM_PORT_MAP_ENTRY_FDC = 0x3F0,
  // I/O port map entry for the HDC (ports 0x300-0x30F).
  Y_PLATFORM_PORT_MAP_ENTRY_HDC = 0x300,
  // I/O port map entry for the DMA controller (ports 0x00-0x0F).
  Y_PLATFORM_PORT_MAP_ENTRY_DMA = 0x00,
  // I/O port map entry for the DMA Page Registers (ports 0x80-0x8F).
  Y_PLATFORM_PORT_MAP_ENTRY_DMA_PAGE = 0x80,
};

// An I/O port map entry. Entries should not overlap.
typedef struct YPlatformPortMapEntry {
  // Custom data passed through to callbacks.
  void* context;

  // The I/O port map entry type.
  YPlatformPortMapEntryType entry_type;
  // Start of the I/O port range.
  uint16_t start;
  // Inclusive end of the I/O port range.
  uint16_t end;
  // Callback to read a byte from an I/O port within the range.
  uint8_t (*read_byte)(struct YPlatformPortMapEntry* entry, uint16_t port);
  // Callback to write a byte an I/O port within the range.
  void (*write_byte)(
      struct YPlatformPortMapEntry* entry, uint16_t port, uint8_t value);
} YPlatformPortMapEntry;

// Register an I/O port map entry in the platform state. Returns true if the
// entry was successfully registered, or false if:
//   - There already exists an I/O port map entry with the same type.
//   - The new entry's I/O port range overlaps with an existing entry.
Y_PUBLIC bool YPlatformRegisterPortMapEntry(
    struct YPlatformState* platform, const YPlatformPortMapEntry* entry);
// Look up the I/O port map entry corresponding to a port. Returns NULL if the
// port is not mapped to a known I/O port map entry.
Y_PUBLIC YPlatformPortMapEntry* YPlatformGetPortMapEntryForPort(
    struct YPlatformState* platform, uint16_t port);
// Look up an I/O port map entry by type. Returns NULL if no entry found with
// the specified type.
Y_PUBLIC YPlatformPortMapEntry* YPlatformGetPortMapEntryByType(
    struct YPlatformState* platform, YPlatformPortMapEntryType entry_type);

// Read a byte from an I/O port by invoking the corresponding I/O port map
// entry's read_byte callback.
Y_PUBLIC uint8_t
YPlatformReadPortByte(struct YPlatformState* platform, uint16_t port);
// Write a byte to an I/O port by invoking the corresponding I/O port map
// entry's write_byte callback.
Y_PUBLIC void YPlatformWritePortByte(
    struct YPlatformState* platform, uint16_t port, uint8_t value);

// ============================================================================
// Execution control
// ============================================================================

// Result of running the platform.
typedef enum YPlatformRunStatus {
  // The machine is running normally. Also returned by YPlatformRun() when it
  // exhausts its tick budget without stopping.
  Y_PLATFORM_RUNNING = 0,
  // The instruction at CS:IP could not be fetched or executed.
  Y_PLATFORM_INVALID,
  // The CPU halted with interrupts disabled and no interrupt pending, so
  // nothing can ever wake it. This is how GLaBIOS signals a fatal error.
  Y_PLATFORM_HUNG,
} YPlatformRunStatus;

// ============================================================================
// Platform state
// ============================================================================

// Caller-provided runtime configuration.
typedef struct YPlatformConfig {
  // Custom data passed through to callbacks.
  void* context;

  // Logger configuration, shared by the platform and every module it owns. If
  // NULL, logging is disabled. The configuration is owned by the caller and
  // must outlive the platform.
  //
  // The platform stamps each log with its tick count and the CPU's CS:IP
  // itself - see YLoggerSource - so a host only says where lines go and
  // which of them it wants.
  YLoggerConfig* logger_config;

  // The size in bytes of direct_memory. Conventional memory is this plus
  // paged_memory's size, and must come to between 64K and 640K; with
  // paged_memory this may be 0.
  uint32_t direct_memory_size;

  // The video adapter installed in the machine. This also determines the
  // display type reported by the PPI's DIP switches, which is what the BIOS
  // branches on when it programs the adapter.
  YVideoAdapter video_adapter;

  // The number of floppy drives, 1 to 4, which the PPI's DIP switches report
  // to the BIOS. 0, the default, is 1.
  uint8_t num_floppy_drives;

  // Type of each floppy drive's mechanism, placed in the Multi-Floppy BIOS
  // Extension option ROM's configuration block at 0xCC000. Any present drive
  // left at Y_FDC_DRIVE_TYPE_NONE (0, the default) is configured as
  // Y_FDC_DRIVE_TYPE_360KB, and drives beyond num_floppy_drives are marked
  // absent (0).
  YFDCDriveType floppy_drive_types[Y_FDC_NUM_DRIVES];

  // Conventional memory that the CPU reads and writes directly, through its
  // direct data window: direct_memory_size bytes from address 0. Required
  // unless direct_memory_size is 0, and YPlatformInit() fails without it.
  //
  // The caller owns the buffer and it must outlive the platform. Conventional
  // memory is plain storage, so the platform reads and writes it directly
  // rather than through a callback; regions that need a callback register one
  // themselves via YPlatformMemoryMapEntry.
  //
  // Addresses above conventional memory are not an error: on the 8086 an
  // access outside installed memory yields garbage rather than faulting, and
  // unmapped reads here return 0xFF.
  uint8_t* direct_memory;

  // Paged conventional memory, as described at YPlatformPagedMemory, or NULL
  // for none. It starts where direct_memory ends, at direct_memory_size, which
  // must then be a multiple of 4KB.
  //
  // An access to it costs more than one to direct_memory even when its page
  // is in a frame: a call and two more loads, against a compare and a load.
  // But direct_memory takes host memory that could have been frames, so where
  // to split the two is the host's to measure.
  //
  // The caller owns it and it must outlive the platform.
  YPlatformPagedMemory* paged_memory;

  // The video adapter's memory, at least vram_size bytes for the adapter named
  // by video_adapter. Required - YPlatformInit() fails without it.
  //
  // Separate from direct_memory because video memory sits above conventional
  // memory in the address space, at 0xB0000 or 0xB8000. A host whose memory
  // buffer spans the whole megabyte can point this into it.
  //
  // The caller owns the buffer and it must outlive the platform.
  uint8_t* vram;

  // The font text modes are drawn in, for a display too narrow for the
  // adapter's own - see YVideoTextFont. All zeros, the default, keeps the
  // adapter's font. The caller owns the glyphs and they must outlive the
  // platform.
  YVideoTextFont video_text_font;

  // Callback invoked when the PC speaker's output changes. frequency_hz is the
  // square wave frequency the speaker should emit, or 0 to turn it off. May be
  // NULL, in which case the speaker is silent.
  //
  // The speaker sounds when PIT channel 2 is producing a tone and both PPI
  // port B bits 0 and 1 are set. This reports current state rather than a
  // stream of events - see YPITConfig.set_pc_speaker_frequency.
  //
  // A frequency deliberately cannot express everything the hardware does. On a
  // real PC the speaker line is the AND of channel 2's output and port B bit
  // 1, driving the cone directly, so turning the speaker off parks that line
  // at a constant level and the cone audibly settles. Neither that click nor
  // the digitized audio some software produces by toggling bit 1 directly can
  // be represented here.
  //
  // However, we're choosing this approach so that basic PC speaker audio will
  // work without requiring PIT to be perfectly cycle accurate.
  void (*set_pc_speaker_frequency)(
      struct YPlatformState* platform, uint32_t frequency_hz);

} YPlatformConfig;

Y_STATIC_VECTOR_TYPE(
    YPlatformMemoryMap, YPlatformMemoryMapEntry,
    Y_PLATFORM_MAX_MEMORY_MAP_ENTRIES)
Y_STATIC_VECTOR_TYPE(
    YPlatformPortMap, YPlatformPortMapEntry, Y_PLATFORM_MAX_PORT_MAP_ENTRIES)

// State of the platform.
enum {
  // The CPU clock, in cycles per second. 4.77MHz is the IBM PC/XT's 14.318MHz
  // crystal divided by three.
  Y_PLATFORM_CPU_CYCLES_PER_SECOND = 4772727,
  // Cycles per millisecond, near enough for the devices that want one.
  Y_PLATFORM_CYCLES_PER_MILLISECOND = Y_PLATFORM_CPU_CYCLES_PER_SECOND / 1000,
  // The PIT is clocked at 1.193MHz, the same crystal divided by twelve, which
  // is a quarter of the CPU clock. Also the minimum value for
  // cycles_per_pit_tick.
  Y_PLATFORM_CYCLES_PER_PIT_TICK = 4,
  // Maximum value for cycles_per_pit_tick (64x 4.77MHz, ~305.5MHz), keeping
  // all 32-bit cycle products and deadlines within range.
  Y_PLATFORM_MAX_CYCLES_PER_PIT_TICK = 256,
  // How often to step the floppy controller's state machine. This is not a
  // clock ratio - the controller is a state machine here rather than a
  // modelled device - so it keeps the rate it had before cycles were counted,
  // to leave floppy timing where it was.
  Y_PLATFORM_CYCLES_PER_FDC_TICK = 20,
};

typedef struct YPlatformState {
  // Caller-provided runtime configuration. Filled in before YPlatformInit(),
  // which is where it is checked, and read-only afterwards.
  YPlatformConfig config;

  // Logger shared by the platform and every module it owns.
  YLogger logger;

  // CPU state, which holds its own configuration.
  YCPUState cpu;
  // Storage for the CPU's decode cache pool and address index, handed to it
  // through YCPUConfig.decode_cache and YCPUConfig.decode_cache_index.
  YCPUDecodeCacheEntry cpu_decode_cache[Y_PLATFORM_DECODE_CACHE_NUM_ENTRIES];
  uint16_t cpu_decode_cache_index[Y_PLATFORM_DECODE_CACHE_INDEX_NUM_ENTRIES];

  // PIC state.
  YPICState pic;

  // PIT state.
  YPITState pit;

  // PPI state.
  YPPIState ppi;

  // Keyboard state.
  YKeyboardState keyboard;

  // DMA controller runtime configuration.
  // DMA controller state.
  YDMAState dma;

  // FDC state.
  YFDCState fdc;

  // HDC state.
  YHDCState hdc;

  // Video state.
  YVideoState video;

  // Memory map.
  YPlatformMemoryMap memory_map;
  // Which memory map entry owns each page of the address space, or
  // Y_PLATFORM_MEMORY_PAGE_UNMAPPED / Y_PLATFORM_MEMORY_PAGE_STRADDLED.
  // Extended by each registration, which only happens while the machine is
  // being set up.
  uint8_t memory_page_map[Y_PLATFORM_NUM_MEMORY_PAGES];
  // I/O port map.
  YPlatformPortMap io_port_map;

  // How many CPU clock cycles have run. Every device in the machine is
  // clocked from this, scaled by cycles_per_pit_tick so that what the guest
  // measures with the timer and video retrace matches guest time.
  uint32_t ticks;

  // Cycles counted towards each device's next tick but not yet used by it.
  uint32_t pit_cycles;
  uint32_t fdc_cycles;
  uint32_t keyboard_cycles;

  // Devices are driven from deadlines rather than clocked on every
  // instruction. The PIT alone would otherwise want ticking about 2.5 times
  // per instruction, three channels at a time, almost always to decrement a
  // counter nothing is watching.
  //
  // Instead each device is brought up to date only when it has something to
  // do, and the instruction path does one comparison against the earliest
  // deadline of any of them. Anything that reads a device's state has to bring
  // that device up to date first, which is what the YPlatformSync* functions
  // do.

  // Whether the DOS idle skip is on - see YPlatformSetDOSIdleSkip(), which is
  // its sole writer. Off after YPlatformInit().
  bool is_dos_idle_skip_enabled;
  // Set when the guest has said it has nothing to do, and cleared by
  // YPlatformRun() once it has skipped the idle time. Only ever set while the
  // idle skip is on.
  bool is_guest_idle;
  // log2(cycles_per_pit_tick) when cycles_per_pit_tick is a power of two (such
  // as 4 at 4.77MHz), or 0 otherwise, so YPlatformSync() can shift instead of
  // dividing on targets without a divide instruction.
  uint8_t pit_tick_shift;

  // Value of ticks when the devices were last brought up to date.
  uint32_t last_sync_ticks;
  // Value of ticks at which the earliest device deadline falls due. Compared
  // as a signed difference against ticks so that it stays correct when the
  // 32-bit cycle counter wraps.
  uint32_t next_event_ticks;
  // Cumulative CPU cycles skipped by YPlatformSkipIdleTime(). Hosts measuring
  // sustained CPU throughput can diff this across a batch (as with ticks) to
  // exclude idle-skipped cycles without writing into core state.
  uint32_t idle_skipped_cycles;

  // CPU clock cycles per 1.193MHz PIT tick, between
  // Y_PLATFORM_CYCLES_PER_PIT_TICK (4, for 4.77MHz) and
  // Y_PLATFORM_MAX_CYCLES_PER_PIT_TICK (256). Set by YPlatformInit() and
  // YPlatformSetCyclesPerPITTick().
  uint32_t cycles_per_pit_tick;

} YPlatformState;

// Initialize the platform state. Returns true if the platform state was
// successfully initialized, or false if:
//   - Conventional memory, direct and paged, is not between 64K and 640K.
//   - direct_memory_size is not 0 but no direct_memory buffer was provided.
//   - paged_memory is set but invalid, or does not start on a 4KB boundary.
//   - No video memory buffer was provided.
// The caller zero-initializes the YPlatformState and fills in the fields of its
// config first. Nothing here zeroes anything: every module's state is a field
// of this one, so the caller's single zeroing covers all of them, and each
// module's init sets only what wants a non-zero value.
Y_PUBLIC bool YPlatformInit(YPlatformState* platform);

// Raise a hardware interrupt to the CPU via the PIC. Returns true if the
// IRQ was successfully raised, or false if the IRQ number is invalid.
Y_PUBLIC bool YPlatformRaiseIRQ(YPlatformState* platform, uint8_t irq);

// Execute one instruction, and bring any device whose deadline has come due up
// to date with the cycles it took.
//
// Note that this is an instruction, not a cycle: a tick runs the instruction at
// CS:IP to completion and charges the clock whatever that cost, so a REP string
// instruction can retire as a single tick worth thousands of cycles. A halted
// CPU retires no instruction but still advances the clock, so that whatever is
// meant to wake it can.
//
// Exactly one, which is what makes this the entry point to step a machine
// with: a host that wants to stop somewhere drives this in a loop and inspects
// the CPU itself. YPlatformRun() batches instructions into a tick instead.
//
// Returns Y_PLATFORM_RUNNING if the machine should keep running.
Y_PUBLIC YPlatformRunStatus YPlatformTick(YPlatformState* platform);

// Run up to max_ticks cycles of the platform, stopping early if a tick returns
// anything other than Y_PLATFORM_RUNNING. Returns the status of the tick that
// stopped the run, or Y_PLATFORM_RUNNING if the full budget was consumed.
//
// Unlike YPlatformTick(), a tick here may run several instructions back to
// back, never past the point where a device is due to be serviced or something
// else needs acting on at an instruction boundary. Nothing observable moves:
// every device still sees every cycle and an interrupt is still delivered
// where it would have been. What is saved is the per-tick work.
//
// max_cycles must be well under 2^31. Progress is measured as an unsigned
// difference from the tick count this call started at, which is what keeps it
// correct across the 32-bit cycle counter wrapping - every 15 minutes of
// emulated time - but that also means a budget approaching 2^32 can never be
// reached, because the difference wraps to zero first. A budget of a display
// frame or so, which is what a host driving the machine in real time passes,
// is nowhere near this.
Y_PUBLIC YPlatformRunStatus
YPlatformRun(YPlatformState* platform, uint32_t max_cycles);

// Set the number of CPU clock cycles per 1.193MHz PIT tick, clamped to
// [Y_PLATFORM_CYCLES_PER_PIT_TICK, Y_PLATFORM_MAX_CYCLES_PER_PIT_TICK] (4 to
// 256).
//
// The FDC, keyboard and video ticks, the event interval and the idle-skip cap
// scale with this ratio, so every device follows the same guest time while the
// CPU runs faster relative to the timer.
//
// Brings every device up to date under the previous ratio first, then clamps
// the cycles already credited towards the next PIT, FDC and keyboard ticks and
// reschedules the next device deadline.
Y_PUBLIC void YPlatformSetCyclesPerPITTick(
    YPlatformState* platform, uint32_t cycles_per_pit_tick);

// The CPU clock, in cycles per second, at the platform's current
// cycles_per_pit_tick: Y_PLATFORM_CPU_CYCLES_PER_SECOND (4,772,727) at 4,
// scaling linearly with the ratio.
Y_PUBLIC_HEADER inline uint32_t YPlatformGetCPUCyclesPerSecond(
    const YPlatformState* platform) {
  return (uint32_t)((uint64_t)Y_PLATFORM_CPU_CYCLES_PER_SECOND *
                    platform->cycles_per_pit_tick /
                    Y_PLATFORM_CYCLES_PER_PIT_TICK);
}

// Turn on or off skipping emulated time when the guest says it has nothing to
// do. Off after YPlatformInit(), and may be switched at any point after it.
//
// MS-DOS waits for a keystroke by polling, not by halting, so an idle command
// prompt costs exactly as much to emulate as a running program - about 390,000
// guest instructions a second, all of them the same loop. It does however
// issue INT 28h, the documented DOS idle interrupt, on each pass: measured at
// the MS-DOS 3.30 prompt, 783 times a second.
//
// With this on, that interrupt makes YPlatformRun() advance the clock straight
// to whichever comes first, the next device deadline or the end of the budget
// it was given, instead of executing the loop until it gets there. The guest's
// own handler still runs; only the waiting is skipped.
//
// Time is advanced rather than discarded, so every device still sees every
// cycle and the guest's timer tick count is unchanged. What does change is
// that a program timing a loop from inside its own INT 28h handler would see
// time jump, which is why this is opt in.
//
// A setter rather than a config field, because the skip is a callback on the
// CPU's interrupt path as well as a flag, and a host may want it only once DOS
// has reached its prompt, which leaves everything before that exactly as it
// would be without it.
Y_PUBLIC void YPlatformSetDOSIdleSkip(
    YPlatformState* platform, bool is_enabled);

// Bring every device up to date with the cycles that have run so far.
//
// Devices are driven from deadlines rather than clocked on every instruction,
// so between deadlines their state lags the CPU. Everything inside the
// platform that reads device state does this for itself, so a caller only
// needs it before inspecting a device directly - most usefully before
// YVideoRender(), so that the frame reflects where the CRT beam has actually
// reached.
Y_PUBLIC void YPlatformSync(YPlatformState* platform);

#endif  // YAX86_PLATFORM_PUBLIC_H
