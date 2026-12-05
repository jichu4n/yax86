# core/src/cpu - the CPU

Why the CPU is shaped the way it is, and what the alternatives measured.
Figures are `dos-boot` on the RP2040, as the root `AGENTS.md` describes;
`core/AGENTS.md` covers the rest of the core.

Most of this is about cost on a Cortex-M0+: no predictor, no speculation,
few registers, a 5-bit immediate offset in `ldr`, and an ABI that returns
anything over four bytes through memory. **Anything on this path that
round-trips through memory costs more than its instruction count suggests.**

## State and config

- **`YCPUConfig` is a field of `YCPUState`**, filled in before `YCPUInit()`
  like every module's. Held by value: a pointer cost **0.34% at `-O3` and
  3.37% at `-O2`** on a path reading config every instruction, and made the
  config an object the caller had to keep alive.
- **Three kinds of field, told apart by what may write them:**
  - **Config** - constructor arguments, checked in `YCPUInit()` and read-only
    after. `decode_cache_num_entries` is read only there, so changing it later
    changes nothing.
  - **Plain state** - `registers`, `flags`, `instructions_retired`,
    `cycles_this_tick`. Nothing derives from them, so tests and debuggers
    write them directly (about 1,400 writes in the tests).
  - **Coupled state** - fields another field's correctness depends on, each
    with a setter as its sole writer: `YCPUSetDirectDataWindow()` and
    `CPUInvalidateInstructionFetchWindow()`, the same discipline as
    `PlatformUpdateEnabledFlags()` and `YPICUpdateUnmaskedRequest()`.
- The direct data window's setter is coupled state, not an aberration: the
  window is derived, and its `data`/`end` pair carries an invariant. A
  setter that passed constructor arguments would be wrong; this one is not.
- **A per-call value is an argument, not a field**: `YCPUTick()`'s
  `max_run_cycles` changes every tick, so it does not go in the config.
- **Where a field sits is worth 1.0-1.7%.** `ldr` encodes about 124 bytes of
  offset, so a field past that costs extra instructions. Config (~70 bytes)
  first measured **1.04% slower at `-O3` and 1.69% at `-O2`** than config
  last, and the 256-byte `code_page_generation` after the decode cache
  fields is worth another 0.56% at `-O2`. Large or cold members go last.

## Instruction decoding

- **`YCPUFetchNextInstruction()` decodes in place** into the caller's
  `YCPUInstruction`. Filling a local and copying it out cost about 19% of
  wall time on a desktop, far more than its 3.5% of instructions: a struct
  written and read straight back makes dependent store-to-load pairs that
  stall, which callgrind and cachegrind do not model.
- A failed fetch leaves partial fields behind; every caller treats it as
  fatal.
- **Each field is settled where it becomes known, not zeroed up front**:
  `opcode`, `size` and `base_cycles` on every success path, `mod_rm` and
  `displacement` under `metadata->has_modrm` (with `displacement` set to 0 when
  the addressing mode has none), and `immediate` (plus `displacement` for direct
  far `CALL`/`JMP`'s segment) when `immediate_size > 0`. Only `prefixes` is
  cleared first. Worth **4.63% at `-O3`** and 3.96% at `-O2`. It is safe
  because a reused destination - `YCPUTick()` reuses one for the life of the
  CPU - keeps nothing an executing instruction reads from the last decode,
  which `ADecodeKeepsNothingOfThePreviousInstruction` pins.
- **`YCPUInstruction` is 12 bytes, and `YCPUModRM` keeps whole bytes.**
  Bitfields for `mod`/`reg`/`rm` measured **0.95% slower at `-O3` and 2.18% at
  `-O2`** (112-120 bytes larger), since every memory operand and cycle
  computation reads them. The rest is packed to hold `YCPUDecodeCacheEntry` to
  16 bytes so 768 slots fit in 12KB, with byte 11 holding `form`:
  - `has_mod_rm`, `displacement_size` and `immediate_size` live only as locals
    during decode; `displacement` is sign-extended to `uint16_t` at decode time
    so `YCPUGetMemoryOperandAddress()` adds it directly with no size switch;
    and direct far `CALL`/`JMP` (`0x9A`, `0xEA`, which carry no ModR/M byte)
    keep their 16-bit target segment in `displacement` and target offset in
    `uint16_t immediate`. Together those shrink the entry to 20 bytes and gain
    **+1.04% on RP2040** (`5.495s` vs `5.552s`) and **+0.43% on RP2350**
    (`3.515s` vs `3.530s`) at 512 slots with the same invariant.
  - `base_cycles` is `uint8_t` (largest value is 46): neutral on both chips
    inside this layout (`5.495s` RP2040, `3.515s` RP2350).
  - Packing `tag` (32 bits) and `prefixes` (high nibble `segment_override`, low
    two bits `repetition_prefix`) shrinks the entry from 20 to 16 bytes with one
    byte spare. At 512 slots, packing costs the RP2040 about 0.21% against the
    20-byte entry (`5.495s` -> `5.500s` for `tag`, `5.506s` with `prefixes`)
    while gaining +1.34% on RP2350 (`3.515s` -> `3.469s`), a trade on the
    reference board that the 50% larger pool at 768 slots more than repays
    (`5.463s`). `YCPUApplySegmentOverride()` extracts and tests the segment with
    one `lsrs #4` (no extra instructions on Cortex-M0+);
    `YCPUExecuteMovsIteration()` is marked `inline` because the shift inside
    `YCPUGetStringSourceOperand()` otherwise pushed it over GCC's `-O3`
    two-call-site inline threshold and sent paged `REP MOVS` iterations through
    a flash veneer (`5.536s` vs `5.506s` on RP2040, -0.54%).
- **The ModR/M `REG` field is read before it is known to exist**, by
  `YCPUGetImmediateSize()`. Only `0xF6`/`0xF7` use it and both have a ModR/M
  byte, but it must be defined, so it lives in a local initialized to 0 -
  cheaper than a branch or a store.

## Instruction fetch

- **The host fills in `YCPUState.instruction_fetch_window`** through
  `YCPUConfig.get_instruction_fetch_window` - a `data` pointer and the
  half-open range it covers - and the fetch reads bytes straight from it.
  Calling `read_memory_byte` per byte instead is worth **9.8%**.
- The host hands back the whole region the address is in, so a jump
  backwards stays inside (`WindowCoversTheRegionBeforeTheFetchAddress`).
  `data == NULL` declines.
- The window persists across instructions as a range, so reopening is a
  compare. `YCPUInstructionFetchState` is the per-decode cursor, holding no
  pointer to the CPU's IP: IP must name the instruction being decoded until
  `YCPUTick()` advances it, and byte-wise writes to `cpu->registers[]` cannot
  stay in a register.
- **A cached pointer is safe where cached bytes would not be**: writes are
  seen by the next fetch, so self-modifying code works. Nothing invalidates
  the window, because map entries cannot overlap, change or be removed. Add
  unregistration and that stops being true.
- The window stops at a segment wrap: IP wraps at 16 bits where the linear
  address does not, so bytes past it take the ordinary path.
- The 8088 suite runs with a window; the mock configs in `cpu_test.cpp` run
  without.

## The decode cache

- **`YCPUConfig.decode_cache` keeps decoded instructions as straight-line
  blocks in a dense ring pool**, indexed by `YCPUConfig.decode_cache_index`, a
  4-way set-associative table of 16-bit byte offsets (`slot *
  sizeof(YCPUDecodeCacheEntry)`) covering every decoded instruction. Each slot
  (`YCPUDecodeCacheEntry`) is 16 bytes: a 4-byte packed `tag` followed by a
  12-byte `YCPUInstruction` (whose trailing byte holds `form`). A run steps
  through consecutive pool slots via `++entry` while
  `!YCPUIsDecodeCacheEntryBlockEnd(entry)` and `!cpu->did_write_code_page`,
  consulting the index only at block entries and control transfers (~15% of
  instructions on CheckIt, ~27% on `dos-boot`, and 32-42% across the seven DOS
  commands).
- **768 pool slots (12KB at 16 bytes each) and 1,024 index entries (2KB, 256
  sets of 4 ways) on every board**, sized independently through
  `YCPUConfig.decode_cache_num_entries` and
  `YCPUConfig.decode_cache_index_num_entries`. Fits both the RP2040
  (`254,224B` of 256KB `RAM` in `pico/picocalc`, leaving `9,968B` between
  `__bss_end__` and `__HeapLimit`) and RP2350 (`517,248B` of 512KB `RAM`,
  leaving `9,088B` between `__bss_end__` and `__HeapLimit`) without taking from
  paging frames. Measured on hardware at 250MHz, `-O3`, 640KB paged against
  512 24-byte slots:
  - CheckIt 3.0 CPU benchmark on RP2350 (`CHECKMAX`, `speed=max`): **1,270
    Dhrystones** against 1,147-1,151 (+10.5%).
  - The seven DOS commands (`pico/bench/workloads/bench.txt`, VM `BENCH`):
    **140.22s** of processor time against 146.62s on RP2040 (**+4.56%**, faster
    on every command, up to +6.61% on `QBASIC`), and **84.81s** against 89.08s
    on RP2350 (**+5.04%**, faster on every command, up to +7.09% on `LINK
    QCARDS` and +5.17% on `QBASIC`).
  - `dos-boot`: **+1.63%** emulated MHz on RP2040 (`5.463s` / 5.249 MHz against
    `5.552s` / 5.165 MHz; +0.83% from the 16-byte layout at 512 slots and
    +0.79% from growing to 768 slots) and **+2.89%** on RP2350 (`3.431s` /
    8.357 MHz against `3.530s` / 8.122 MHz; +1.78% layout and +1.09% from 768
    slots), with the `dos-boot` invariant unchanged (`2,397,746` / `28,674,947`)
    and `core .text` smaller by 616B on RP2040 and 1,140B on RP2350.
- **Every decoded instruction is indexed, not only block starts.** Real DOS
  compilers and interpreters jump into the middle of blocks frequently; a
  start-only index measured **25.3% slower** on the seven commands on RP2350
  (`124.86s` against `89.33s` and `93.23s` direct-mapped) because mid-block
  jumps missed and re-decoded the remaining tails.
- **Lazy eviction with a blind 4-way LRU shift (`YCPUDecodeCacheIndexPush()`),
  and a 32-bit packed `tag` word (`address` in bits 0..19, `generation` in bits
  20..27, `invalid` in bit 28, `block_end` in bit 30).** Overwriting a ring
  slot or invalidating a page does not scan or remove old index entries, and
  `YCPUDecodeBlock()` does not probe the index before decoding ahead: explicit
  eviction removal plus per-slot deduplication and live-entry probing added
  ~150-165 host cycles per decoded instruction on RP2350 and made the seven
  commands **7.5% slower** (`96.61s` against `89.06s`, losing -7.55% on
  `QBASIC` on RP2040) despite decoding slightly fewer instructions. Checking
  even way 0 before decode-ahead measured 0.3% slower (`89.60s` against
  `89.33s`). Lookup compares `((candidate->tag ^ expected_tag) << 2) == 0`
  (one load, one shift and one branch on Cortex-M0+, ignoring bit 30 while
  requiring bit 28 to be clear), so writing `Y_CPU_DECODE_CACHE_INVALID_TAG`
  (bits 28 and 30 set) into every disowned or page-invalidated slot ensures a
  stale index entry never matches even while `code_page_generation[page]` is 0.
  Keeping bit 30 (rather than bit 31) for `block_end` keeps every enum constant
  within signed 32-bit `int` for strict C99 `-Wpedantic`, and testing it compiles
  to `lsls #1; bpl`.
- **Way 0 is checked inline in `YCPUTick()`; ways 1..3 and block decoding live
  out of line in `YCPUFetchNextInstructionSlow()` and `YCPUDecodeBlock()`**,
  both `Y_HOT Y_NOINLINE` in SRAM. Way 0 serves ~98% of index hits on
  `dos-boot` and 76-95% across the seven DOS commands (75.9% on `QBASIC` up to
  95.2% on `SIEVE`). Promoting a way 1..3 hit to way 0 (LRU) is worth **+1.1%
  on `dos-boot`** on RP2040 (`5.623s` vs `5.683s` FIFO) and +1.9% on RP2350.
  Moving `YCPUDecodeBlock()` to flash saves ~1.2KB SRAM but costs 0.4% on
  RP2040 `dos-boot`, 1.0% on RP2350 `dos-boot`, and 2.6% on CheckIt (1,151 vs
  1,182).
- **Index entries store byte offsets (`slot * 16 <= 32,752`), non-negative as
  `int16_t`**, avoiding a multiply per way and using a signed `< 0` emptiness
  test against `Y_CPU_DECODE_CACHE_EMPTY_INDEX` (`0xFFFF`) without literal-pool
  loads on Cortex-M0+. The pool size (`decode_cache_num_entries`) need not be a
  power of two (`[2, 2048]`), while the index size
  (`decode_cache_index_num_entries`) must be a power of two in `[4, 32768]`.
- **The set hash is `address ^ (address >> 8) ^ (address >> 14)`.** Compiles to
  four shifts/XORs on Cortex-M0+, whereas `(address * 0x9E3779B1u) >> 24`
  expands to ~14 shift/add/sub instructions on Cortex-M0+ and scored 1,083 vs
  1,182 Dhrystones on CheckIt; dropping the `>> 14` term scored 1,151.
- **A hit is used in place**: the executor gets `&entry->instruction`, and
  `YCPUDecodeBlock()` decodes straight into the pool slot. Copying measured
  **3.25% slower**. Safe because no handler writes through its
  `YCPUInstruction`.
- **The storage and its sizes are constructor arguments in `YCPUConfig`**,
  validated by `YCPUInit()` and copied to `YCPUState` ahead of
  `code_page_generation[2048]` so every hot field stays within Cortex-M0+
  immediate `ldr` offset. Invalid counts or a NULL index leave
  `cpu->decode_cache == NULL`.
- **A decode records its cost**: `YCPUInstruction.base_cycles` (`uint8_t`, max
  46) is the opcode's base cost plus the effective address time, read through
  the decoder's `metadata` pointer (indexing `YCPUOpcodeTable` from the caller
  is 0.63% slower). Worth **2.83% at `-O3`**; `AHitChargesForTheAddressItComputes`
  and `ARunStopsAtTheBudget` catch it going stale.
- **The fetch and run loop carry a `YCPUDecodeCacheEntry*`**, not the
  `YCPUInstruction*` inside it (carrying the instruction pointer costs **0.68%
  at `-O3`** from an extra live pointer across the back-edge), and
  `YCPUDecodeInstructionFromFetchState()` (`Y_HOT`) has a single hot call site
  in `YCPUDecodeBlock()` so the decoder is not duplicated; uncached single
  fetches go through `YCPUFetchNextInstructionUncached()` (`Y_NOINLINE`, in
  flash).
- **Block boundaries and speculative decode-ahead**: a block ends after any
  instruction that can transfer control or modify `CS`/`IP`
  (`YCPUInstructionEndsBlock()`), at `Y_CPU_DECODE_CACHE_MAX_BLOCK_LENGTH` (32),
  at the end of the ring pool, at a 512-byte code page boundary, at a 64KB
  segment boundary, or at the end of the open fetch window. For `count > 0`,
  `fetch_state.can_use_slow_path` is cleared and `bytes_remaining` is clamped to
  the current page, segment and open window, so decode-ahead never triggers a
  speculative page fault or MMIO read.
- **The cache is keyed by 20-bit linear address, while a block's segment-end
  boundary is computed from the `IP` it was decoded at.** Reaching an already
  cached block later through a different `CS:IP` alias where the block would
  cross `IP = 0xFFFF` would step linearly past `0xFFFF` rather than wrapping
  within the new segment (the same linear-key trade-off single-instruction
  caching had for one instruction).
- **`code_page_generation` and `cpu->did_write_code_page` are the invalidation
  mechanism**: one byte per code page, recorded by each entry and compared on
  use. Zero says the cache holds no decode from the page; anything else is a
  wrapping count of the writes to it since one was cached. The CPU counts in
  `YCPUWriteRawMemoryByte()`, where operands, stack pushes and vector writes
  end up, so a host reports only writes made some other way - the platform
  does, in `YPlatformWriteMemoryByte()`, for DMA. Without write counting, DOS
  loads over the boot sector unseen: the first prototype retired 13,247,281
  instructions. `YCPUNotifyMemoryWrite()` also sets `did_write_code_page`
  (sitting in the padding byte after `is_halted`) whenever a write hits a page
  with non-zero generation; `YCPUTick()` clears it on block entry and falls
  through only while `!YCPUIsDecodeCacheEntryBlockEnd(entry) &&
  !cpu->did_write_code_page`.
  Checking `did_write_code_page` beat re-reading `code_page_generation[address
  >> 9]` per fall-through step on both `dos-boot` (+0.15% RP2040, +0.96%
  RP2350) and CheckIt (1,182 vs 1,151).
- **A count coming back round discards that page's decodes and no others**,
  since an entry taken 255 writes ago would look current.
  `YCPUInvalidateDecodeCachePage()` walks the pool for that page's slots, sets
  `tag = Y_CPU_DECODE_CACHE_INVALID_TAG`, and leaves the page at zero so its
  writes go uncounted until an instruction is cached from it again. A stack or
  data page therefore never causes a walk. Discarding every decode instead (and
  counting writes to every page) let the stack wrap a counter every 256 pushes:
  measured under the single-entry cache, QBasic decoded 50.6% against 32.7%,
  two compilers and a linker 44-45% against 28-30%, the seven commands on the
  PicoCalc took 174.2 seconds against 156.6, and `dos-boot` gained 2.86% paged
  and 2.52% direct from per-page invalidation.
- **Code pages are 512 bytes, sized on real programs.** Writes to a page send
  its instructions back through the decoder, and DOS programs keep the data
  they write close to the code they run: measured under the single-entry cache,
  at 4KB QBasic decoded 6.9% of all its instructions again only because its
  page had been written (and none at 1KB), dropping total decoded share from
  32.7% to 25.6% for QBasic and from 28.3% to 23.3% for Turbo C. On the
  PicoCalc at 640KB the seven commands took 151.9 seconds against 156.5 at 4KB
  and 152.3 at 1KB, and the 1KB more of counters bought the compiled sieve
  4.8%. Below 512 bytes more instructions cross into the next page, which are
  never cached, and the share rises again (26.5% for QBasic at 256 bytes).
- **Not caching is as load-bearing as caching**: an instruction straddling a
  code page or segment boundary is never entered in the index (`count == 0`
  leaves `tag = Y_CPU_DECODE_CACHE_INVALID_TAG`), and every slot is disowned
  before decoding into it so a failed or truncated decode leaves nothing
  matchable behind. `YPlatformUpdateAfterMemoryMapChange()` calls
  `YCPUInvalidateDecodeCache()` to drop everything when a region registration
  changes ownership without writing memory.
- **Changing where runs end moves `dos-boot`'s counts, not emulation**: the
  block pool moved `dos-boot` to 2,397,746 instructions / 28,674,947 cycles
  paged at 640KB, 2,348,578 / 28,169,209 direct at 128KB, and 2,396,874 /
  28,672,427 direct at 384KB. Because `YCPUTick()` decodes a missed target block
  mid-run and carries on rather than ending the tick on a miss, pool size no
  longer affects where runs end, so growing from 512 to 768 slots leaves these
  counts unchanged. With `Y_CPU_MAX_INSTRUCTIONS_PER_TICK` at 1, `master` and
  the block pool give identical counts on every layout (2,396,864 / 28,664,660
  paged, 2,347,759 / 28,159,784 direct 128KB, 2,396,312 / 28,665,836 direct
  384KB).
- **The 8088 suite supplies a cache** (`max_run_cycles = 0`, running one
  instruction per tick); hits, fall-through, mid-block jumps, eviction,
  invalidation and self-modifying code are covered by `decode_cache_test.cpp`,
  `instructions_per_tick_test.cpp`, and `platform_decode_cache_test.cpp`.
- `YCPUWriteRawMemoryByte()` stays unmarked: `Y_HOT` is **0.71% worse at
  `-O3`** without paging and neutral-to-worse with paging (`5.073s` vs `5.071s`
  RP2040, `3.246s` vs `3.244s` RP2350). With `YCPUInvalidateDecodeCachePage()`
  marked `Y_NOINLINE`, `YCPUWriteRawMemoryByte()` inlines completely at `-O3`
  with no out-of-line flash copy or veneer.

## The direct data window

- **Operand, stack and interrupt-vector accesses index
  `YCPUState.direct_data_window`** rather than calling into the host, which
  was two calls, one indirect, and a map lookup. Worth **3.28% at `-O3`** and
  5.78% at `-O2`, with a core 552 and 712 bytes smaller. It covers everything
  that goes through `YCPUReadRawMemoryByte()` and `YCPUWriteRawMemoryByte()`.
- **It is set, not asked for**: data accesses are scattered, so a callback
  per access would have no locality to use. The host calls
  `YCPUSetDirectDataWindow()` once.
- **`end` is how far memory is directly indexable, not how much there is.**
  A host whose memory is partly behind a bus or driver hands over the part
  that is, and serves the rest through the callbacks and the memory map. Do
  not reintroduce the assumption that the window is all of RAM.
- `end` is exclusive, like the fetch window's, and there is no `start` -
  guest RAM begins at 0 - so the bounds test is one unsigned compare.
  `end` is 0 exactly when `data` is NULL, so the compare needs no null check;
  set it only through `YCPUSetDirectDataWindow()`. A map entry's `end` is
  inclusive, hence the platform's `+ 1`.
- The platform derives it from the entry covering address 0, only while that
  entry reads and writes the same buffer - video memory writes through a
  callback, so it is correctly excluded. Registration recomputes it.
- A word straddling the top has its halves take different paths
  (`WordStraddlingTheTopOfTheWindow`).
- **Outside the direct window, an access calls one of four `Y_HOT Y_NOINLINE`
  paged helpers** (`YCPUReadMemoryByteOutsideDirectWindow()`,
  `YCPUWriteMemoryByteOutsideDirectWindow()`,
  `YCPUReadMemoryWordOutsideDirectWindow()`,
  `YCPUWriteMemoryWordOutsideDirectWindow()`), which try the paged data window
  and fall back through `Y_NOINLINE` flash helpers to the host callbacks (or
  two byte accesses when a word straddles a page boundary). Keeping the four
  helpers `Y_NOINLINE` keeps the inlined direct-window fast paths small enough
  for `YCPUReadMemoryOperandWord()` and `YCPUWriteMemoryOperandWord()` to
  inline into `YCPUReadRegisterOrMemoryOperand()`, `YCPUWriteOperandAddress()`,
  and stack handlers in SRAM — winning on both direct and paged builds (see
  "platform - paged memory" in `core/AGENTS.md`). Measured with paging off
  (`dos-boot`, `pico/bench`, RP2040 at 250MHz, `-O3`): inlining the paged test
  into every access cost 2.6%, moving the callback out of line was **2.6%
  faster** (`4.6269s` vs `4.7458s`), and putting the helpers in flash rather
  than SRAM was 0.26% slower.
- The 8088 suite supplies a window - a sabotaged read fails within one opcode
  - and `CPUTestHelper` and the mocks run without one.

## Prefix decoding

- **Each prefix group is one masked compare**: segment overrides are
  `001ss110` and LOCK/REP `111100rr`. `ss` is in the order `Y_CPU_ES` to
  `Y_CPU_DS` are numbered, so the register is an offset from `Y_CPU_ES`.
  Worth 5-8% of host instructions below `gcc -O3` and `clang -O2`; at or
  above them both compilers derive it themselves.
- Prefixes are decoded into the packed `prefixes` byte as they are fetched:
  the segment override in the high nibble (`0` = `Y_CPU_NO_SEGMENT_OVERRIDE`,
  which is `Y_CPU_AX` and never a segment, or `Y_CPU_ES..Y_CPU_DS`) and the
  repetition prefix in the low two bits (`0`, `2`, `3`), so a zeroed
  instruction is correct. LOCK is consumed and not recorded.
- **Classify and record in one pass**: `YCPUApplyPrefixByte()` returns whether
  it consumed the byte. Splitting the two costs 0.7% on clang.
- Test `0xF0`-`0xF3` as a range, not a mask - one subtract and compare - and
  before the segment test, since most bytes are not prefixes and run both.
- `Y_CPU_MAX_PREFIX_BYTES` bounds a run of prefixes, which would otherwise
  fetch forever - a real 8086 hangs there too. 247 prefixes plus 8 bytes of
  instruction is the 255 a `uint8_t` `size` can add to IP. `LOCK ES: REP
  MOVSB` is legal, so it has to be generous.

## The execute path

- **`YCPUTick()` dispatches every decoded slot through
  `YCPUFormHandlers[instruction->form](cpu, instruction)`**, a table of `Y_HOT`
  handlers in SRAM indexed by `YCPUInstruction.form` (settled once at decode
  time by `YCPUClassifyInstructionForm()` in byte 11 of the 12-byte
  `YCPUInstruction`, keeping 16-byte slots). Entry 0
  (`Y_CPU_FORM_GENERIC`) is `YCPUExecuteGenericForm()`, which falls back to
  `YCPUOpcodeTable[instruction->opcode]`. The other 78 entries cover:
  - 15 core register, immediate and branch forms (`Jcc` unsigned and signed
    including `0x60`-`0x6F` aliases, `MOV r16,r16` both directions,
    `MOV r16,imm16`, `PUSH`/`POP r16`, `ADD`/`SUB`/`CMP r16,simm8`,
    `TEST r8,r8`, `CALL rel16`, `RET` including `0xC1`, `LOOP`, `JMP rel8`).
  - 25 memory, stack and non-REP string forms (`MOV AX,moffs`, `MOV` r16/m16
    and r8/m8 both directions, `MOV Sreg,m16`, `MOV m16,imm16`, `MOV m8,imm8`,
    `LES`/`LDS`, `LEA`, `PUSH`/`POP Sreg`, `PUSH m16` including REG 7 alias,
    `RETF` including `0xC9`, `SUB`/`ADD`/`CMP r16,m16`, `CMP m16,r16`,
    `CMP r8,m8`, `CMP m8,r8`, `CMP m16,simm8`, `CMP m8,imm8` including `0x82`,
    `INC m16`, non-REP `LODSW` and `STOSW`).
  - 38 tail register, immediate, shift, flag and multiply forms (bi-directional
    `ADD`/`SUB`/`CMP`/`OR`/`XOR`/`ADC`/`SBB r16,r16`, `ADD`/`XOR`/`MOV r8,r8`,
    `MOV r8,imm8`, `MOV Sreg,r16`, `MOV r16,Sreg`, `CMP AL,imm8`,
    `CMP AX,imm16`, `ADD AX,imm16`, `TEST AL,imm8`, `ADC`/`SBB r16,simm8`,
    `CMP r8,imm8` including `0x82`, `INC`/`DEC r16`, `XCHG AX,r16` including
    `NOP`, `XCHG r8,r8`, `CBW`, `CLC`/`STC`/`CLI`/`STI`/`CLD`/`STD`,
    `PUSHF`/`POPF`, `CALL far`, `JMP rel16`, `SHL`/`SHR`/`RCL r16,1`,
    `SHL`/`SHR r8,1`, `NOT r16`, `MUL r16`, `IMUL m16`).
- **Keep `YCPUClassifyInstructionForm()` `Y_NOINLINE` in flash, backed by a
  separate `YCPUOpcodeFormTable[256][2]` (512 B in flash)**: classification runs
  only once per decoded instruction on cache miss. `[opcode][0]` holds the form
  for non-ModR/M opcodes and `mod != 3` memory operands, `[opcode][1]` holds
  `mod == 3` register operands, and values `>= Y_CPU_NUM_FORMS` dispatch to a
  small sentinel `switch` for group opcodes and non-REP string ops. Adding more
  forms adds zero code size to the classifier or decoder. Alternatives measured
  on 640KB paged `dos-boot` at 250MHz, `-O3` with 40 forms (invariant unchanged
  at `2,397,746` / `28,674,947`):
  - Out-of-line flash `switch`: `3.7608s` RP2040, `2.3858s` RP2350
    (`core .text` 109,442 / 107,110 B).
  - Adding `uint8_t forms[2]` inside `YCPUOpcodeMetadata` (pads 8 B → 12 B,
    breaking 8-byte RP2040 XIP cache lines and stride-8 indexing): `3.7670s`
    RP2040 (-0.17%), `2.4124s` RP2350 (-1.10%), +520 B / +548 B larger than a
    separate table.
  - Separate `YCPUOpcodeFormTable[256][2]` inlined into
    `YCPUDecodeInstructionFromFetchState()`: `3.7489s` RP2040 (+0.32%),
    `2.4081s` RP2350 (-0.93%), +48 B / +72 B SRAM.
  - **Separate `YCPUOpcodeFormTable[256][2]` inside `Y_NOINLINE`
    `YCPUClassifyInstructionForm()`**: **`3.7411s`** RP2040 (+0.52%),
    `2.4127s` RP2350, -948 B / -440 B `core .text` and -8 B SRAM on RP2040.
    Inlining a `switch` classifier into `YCPUDecodeInstructionFromFetchState()`
    earlier cost +544 B SRAM on RP2040 and +920 B on RP2350 for 0.00% on RP2040
    (`3.7633s` both ways) and 0.10% on RP2350 (`2.3897s` vs `2.3874s`).
- **Memory form helpers fuse effective-address resolution with the direct and
  resident paged fast paths, marked `Y_HOT Y_NOIPA`**:
  - `YCPUReadEffectiveMemoryByte/Word()` and
    `YCPUWriteEffectiveMemoryByte/Word()` resolve ModR/M effective addresses
    inline via `YCPUComputeMemoryOperandAddress()` and check both
    `direct_data_window` and resident `paged_data_window` frames via the shared
    `YCPU{Read,Write}PagedMemory{Byte,Word}()` helpers (also used by
    `*OutsideDirectWindow()`) before falling back to cold flash helpers, so
    single-access memory forms make one call instead of three. Forms with an
    explicit or reused address (`MOV AX,moffs`, `LODSW`, `STOSW`, `LES`/`LDS`,
    `INC m16`) call `YCPUReadMemoryAddressWord()` /
    `YCPUWriteMemoryAddressWord()` (`Y_HOT Y_NOINLINE`), which inline the same
    shared resident paged helpers.
  - `Y_NOIPA` (`__attribute__((noipa))` on GCC, `Y_NOINLINE` elsewhere, in
    `util/common.h`) on `YCPUGetMemoryOperandAddress()` and the four
    `YCPU*EffectiveMemory*()` helpers stops GCC's IPA-SRA from splitting
    `const YCPUInstruction* instruction` into four scalar fields (5-6 total
    arguments), which otherwise forced a 12-24 byte stack frame and stack-arg
    spills in every ModR/M memory form handler (e.g. `YCPUFormMovR16M16` drops
    from 36 to 18 bytes and `YCPUFormMovM16Imm16` to 12 bytes).
  - Alternatives measured on 640KB paged `dos-boot` at 250MHz, `-O3` (invariant
    unchanged at `2,397,746` / `28,674,947`):
    - Separate `GetMemoryOperandAddress` + `Read/WriteMemoryAddress*` calling
      `OutsideDirectWindow`: `3.9105s` RP2040, `2.4404s` RP2350.
    - Inlining the resident paged fast path inside `Read/WriteMemoryAddress*`:
      `3.8202s` RP2040, `2.4142s` RP2350.
    - Fused `Read/WriteEffectiveMemory*` (`ClassifyInstructionForm` inlined):
      `3.7633s` RP2040, `2.3874s` RP2350 (5,360 B / 3,912 B free SRAM in
      `pico/picocalc`).
    - **`Y_NOINLINE` on `YCPUClassifyInstructionForm` + `Y_NOIPA` on the five
      EA helpers**: **`3.7633s`** RP2040, **`2.3897s`** RP2350 (6,240 B /
      5,152 B free SRAM in `pico/picocalc`).
    - Routing `YCPUPop()`/`YCPUWriteToStackTop()` through
      `Read/WriteMemoryAddressWord` saved another 416 B of SRAM and was 0.06%
      faster on RP2350 (`2.3882s`) but 0.61% slower on RP2040 (`3.7865s`)
      because GCC stopped constant-propagating `Y_CPU_SS`, so `YCPUPop()` and
      `YCPUWriteToStackTop()` stay unchanged.
- **Why a form-indexed function pointer table beat both `switch(form)` and
  per-slot function pointers** (all measured with the same 15 forms and folded
  continue checks on 640KB paged `dos-boot` at 250MHz, `-O3`, against master
  `4.8470s` RP2040 / `3.1193s` RP2350, invariant unchanged at `2,397,746` /
  `28,674,947`):
  - Out-of-line `switch(form)` (`Y_NOINLINE`): `4.6333s` (+4.61%) RP2040,
    `2.9231s` (+6.71%) RP2350 (+1,024 B SRAM). GCC pushes 5 registers and
    allocates a 20-byte stack frame for the shared switch body even on leaf
    forms like `MOV r16,r16`, and generic instructions take an extra call hop.
  - Inlined `switch(form)` in `YCPUTick()`: `4.4588s` (+8.71%) RP2040,
    `2.8418s` (+9.76%) RP2350 (+1,088 B SRAM).
  - Per-slot function pointer in `YCPUDecodeCacheEntry` (20-byte slots, +3,072 B
    SRAM): `4.3160s` (+12.30%) RP2040, `2.7991s` (+11.44%) RP2350 (1.47% slower
    than the table on RP2350 because of 20-byte stride arithmetic and 3KB more
    SRAM).
  - **`YCPUFormHandlers[form]` table (16-byte slots, `uint32_t remaining`)**:
    **`4.3388s` (+11.71%, 6.609 MHz, 138.6% of 8088)** RP2040 and **`2.7579s`
    (+13.10%, 10.397 MHz, 218.0%)** RP2350, for +1,168 B / +1,216 B SRAM in
    `pico/picocalc` (leaving 9,216 B free on RP2040 and 8,400 B on RP2350).
    Each form is an independent leaf function (e.g. 16 bytes with zero stack
    pushes for `MOV r16,r16`), so adding further forms adds no register
    pressure to `YCPUTick()` or sibling handlers. On the seven DOS commands
    (`workloads/bench.txt`), total processor time drops from `128.795s` to
    `118.816s` (**+8.40%**) on RP2040 and `77.045s` to `70.960s` (**+8.57%**)
    on RP2350 (faster on every command, up to +23.1% / +22.8% on `SIEVE`), and
    CheckIt 3.0 (`CHECKMAX`, RP2350) rises from `1,535` to `1,754`-`1,768`
    Dhrystones (**+14.7%**).
- **Keep `YCPUFormHandlers`, `YCPUFormJccFlagBitmasks`, and
  `YCPUFormClearSetFlagBitmasks` in flash, and demote superseded generic
  handlers out of SRAM**: placing the small dispatch tables in SRAM with
  `Y_HOT_DATA` measured neutral (`4.3498s` vs `4.3491s` RP2040, `2.7563s` vs
  `2.7580s` RP2350). At 78 forms (>95% of non-port traffic specialised),
  removing `Y_HOT` from the 27 superseded generic instruction handlers in
  `instructions_{add,bool,cmp,ctrl_flow,group_1,group_2,mov,stack,sub}.c`
  reclaimed ~2.8 KB of SRAM so `pico/picocalc` stays at `6,000 B` free on
  RP2040 and `4,696 B` free on RP2350 (without demoting them, `pico2`
  `pico/picocalc` overflowed 512 KB RAM by 232 B), while measuring 0.06% faster
  on RP2040 (`3.5000s` vs `3.5019s`) and 0.49% slower on RP2350 (`2.2228s` vs
  `2.2119s`). Generic `Y_HOT` marks remain on port I/O (`instructions_io.c`),
  bulk/REP string handlers (`instructions_string.c`), and `CWD`.
- **`YCPUExecuteInstruction()` stays the generic reference path**: it looks up
  `YCPUOpcodeTable[instruction->opcode]` and delegates to
  `YCPUExecuteDecodedInstruction()`. `specialised_handler_test.cpp` and
  `hardware_test.cpp` run instructions through both `YCPUExecuteInstruction()`
  and `YCPUTick()` in lockstep and assert identical registers, all 16 flag
  bits, memory, cycles, and `code_page_generation` write counts.
- **Every table entry has a handler.** The eight prefix bytes can never reach
  `opcode` after a fetch; they point at `YCPUExecuteInvalidOpcode()` for a
  hand-built instruction. `EveryEntryHasAHandler` keeps a later entry from
  being a call through null.
- **Keep instruction execution out of line from `YCPUTick()`**: on Cortex-M0+,
  the run loop and executor compete for the same few registers, so folding the
  executor into `YCPUTick()` spills both (inlining `switch(form)` into
  `YCPUTick()` measured 2.8% slower on RP2040 and 3.0% slower on RP2350 than
  calling the out-of-line `YCPUFormHandlers[]` leaf handlers, consistent with
  the earlier 31% slowdown when `YCPUExecuteDecodedInstruction()` was inlined
  into `YCPUTick()`). `YCPUExecuteDecodedInstruction()` is reached only from
  `YCPUExecuteInstruction()` (no longer on the `YCPUTick()` path); its `Y_HOT
  Y_NOINLINE` marks (20 bytes in SRAM) are left untouched here so its placement
  does not shift surrounding layout without a dedicated measurement.

## Operand dispatch

- **A `switch` on width and an `if` on address type, not function pointer
  tables.** Worth **3.20% at `-O3`** and 1.89% at `-O2`: an indirect call is
  two loads and an unpredictable branch, more than the handlers it reached.
  The larger half is second-order: a function in a table must exist out of
  line, and without the tables seven of eight leaf handlers vanish - the core
  is **1,208 bytes smaller at `-O3`**.
- Check whether a table's callers really index it: `instructions_mov.c` used
  `kReadImmediateValueFn[Y_CPU_WORD]`, a constant index, which is a direct
  call written the long way.
- **Switch on the width but not the address type.** `YCPUWidth width : 1` has
  no value outside the enum, so its `default` compiles away and the switch is
  one bit test. `YCPUOperandAddress.type` is a whole byte under
  `-fshort-enums`, with 254 values outside the enum, so a switch on it emits a
  live third branch: **1.06% at `-O3`**. Narrowing it to a 1-bit field makes
  the switch free but every operand writes the field, a read-modify-write:
  **0.22% worse** (0.10% at `-O2`), with a larger core. The switch on the
  whole byte is 0.70% at `-O2`. Both were measured; do not "tidy" either. The
  distinction is bitfield width, not enum size.
- `YCPUOpcodeMetadata` is four byte fields then the handler pointer, 8 bytes
  with no padding, a 2,048-byte table read with single `ldrb`s, and no
  redundant `opcode` field.
- `-Os` loses 1.00% to the dispatch, recovered by `Y_ALWAYS_INLINE` on the six
  wrappers at a cost of 0.26%/0.06% at `-O3`/`-O2` - not taken.
- `YCPUReadImmediateOperand()` is the one wrapper left out of line, in flash.
  `Y_HOT` is 0.11% better at `-O3` and 0.35% worse at `-O2`; unmarked.

## Operand values

- **An operand value is a number, not a struct**: `YCPUOperandValue` is a
  `uint16_t` passed by value. As a width plus a union it was a struct in
  memory - **23.15% at `-O3`** and 9.72% at `-O2`, the largest result here,
  with a core 3,236 bytes smaller at `-O3` and 1,972 at `-O2`.
- **The mechanism is the ABI**: AAPCS returns a composite over four bytes
  through memory, and Thumb-1 GCC turns a small copy it cannot do in aligned
  words into a call to `memcpy`. Reading a register operand came out as
  `memset(10)`, `memcpy(4)` and `memcpy(10)` through veneers into flash -
  5.4% of `dos-boot`, found by an on-target profile. **When a structure on
  this path is suspect, look for calls to `__wrap_memcpy` before theorizing.**
- **A byte value has a zero high byte**, so widening is free. Every byte
  producer truncates; `YCPUReadRegisterOperandByte()` is the one that has to,
  and eight unit tests and the 8088 suite fail without its cast. **Sign
  extension takes the width explicitly**, `YCPUFromSignedOperandValue()` and
  `YCPUFromSignedOperand()`.
- An unreachable width arm returns `Y_CPU_UNREACHABLE_OPERAND_VALUE`,
  `0xFF` - open bus, and legal at either width where `0xFFFF` is not.
- **Sign extension is one test, byte or not**, not a switch with a return
  for the values outside the enum a width can hold. That return is a third
  path, and inlined into `IMUL` and `IDIV`, GCC carries it on to their next
  table lookup by width and warns that the index can be 2 (`-Warray-bounds`
  on every Pico build). Taking it out also measured **0.31% faster at
  `-O3`**, but not from sign extension, which only `SAR`, `NEG`, `IMUL` and
  `IDIV` use: the four shrank by 216 bytes, and GCC then stopped inlining
  `YVideoGetMode()` into `YPlatformWriteMemoryByte()`, both in SRAM, which
  made the latter 148 bytes smaller. An inlining side effect, which a later
  change can move again.
- **Never initialize an operand with a designated initializer** - `YCPUOperand
  operand = {.address = {...}}`: C zeroes the unnamed members, a `memset` of
  the whole struct. Assigning fields one at a time is **3.46% at `-O3`** from
  that one function.
- **`YCPUOperandAddress` is flat and four bytes**, so it returns in `r0`.
  Both arms of the old union were a register index and a small number, so
  they share fields: `register_index` (the register, or the segment for
  memory) and `offset` (0 or 8 within the register, or the effective
  address). Against master:

  | | `-O3` | `-O2` |
  | --- | --- | --- |
  | passing the address by pointer | +11.07% | +6.68% |
  | shrinking it to four bytes | **+15.67%** | **+22.67%** |
  | both together | +8.83% | +21.16% |

  **Making a hot struct fit the return register beats routing it through
  memory, and the two fight**: once it fits, an out-parameter forces a store.
- After this the core calls `memcpy`/`memset` nowhere - check with:
  ```sh
  arm-none-eabi-objdump -d build-pico/O3/yax86_pico_bench.elf |
      grep -cP 'bl\t2000....\s<____wrap_mem'
  ```
- `YCPUMemoryAddress.segment_register_index` is a `uint8_t`, since
  `YCPUApplySegmentOverride()` writes it through a pointer and an enum's
  width varies by target - four bytes in the native tests.
- **`YCPUOperand` (six bytes) goes back through a pointer**, the seven readers
  taking a `YCPUOperand*` last - and that pays only with `Y_ALWAYS_INLINE` on
  `YCPUReadOperandValue()`:

  | | `-O3` | `-O2` |
  | --- | --- | --- |
  | the out-parameter alone | **-5.46%** | -1.07% |
  | the inline mark alone | +0.11% | +1.98% |
  | both | **+0.97%** | **+4.15%** |

  Alone, the out-parameter shrank `YCPUReadRegisterOrMemoryOperand()` enough
  that GCC stopped inlining `YCPUReadOperandValue()`, which lives in flash -
  every operand read grew a veneer - at 94 bytes against 244, the smaller
  version was the slower. **Check what a changed function calls, not only
  its size.** The mark costs 608 bytes at `-O3` and 624 at `-O2`.

## What an instruction costs

- Cycles are a base per opcode, plus effective address time, plus four per
  byte moved over the 8-bit bus. The first two are fixed by the encoding and
  cached in `base_cycles`; the third is charged from the accesses that
  happen, so an instruction touching memory it has no reason to is billed.
- **A store resolves its destination with
  `YCPUGetRegisterOrMemoryOperandAddress()` and writes with
  `YCPUWriteOperandAddress()`**, never reading it first: a read makes `MOV
  [BX],AX` 23 cycles instead of 15. No architectural test sees this - only
  `cycles_test.cpp`, which asserts `cycles_this_tick`.
- **Any change to cycle costs moves the `dos-boot` invariant**: cheaper
  stores give the guest's timer loops more turns per PIT tick, so retired
  instructions go up as cycles go down.

## Bulk string runs

- **A `REP MOVS` or `REP STOS` entirely inside the direct data window runs as
  a loop over it**, not element by element through operand machinery and a
  function pointer. Worth **3.10% at `-O3`**. `REP SCAS`/`CMPS` read flags
  per element and stop on them, so there is no run to plan; `REP LODS` would
  do nothing one iteration does not.
- **The element path is the definition**: the bulk path must leave identical
  memory, registers, flags and cycles, and `string_bulk_test.cpp` runs each
  case both ways and compares all four. Each of eight deliberate breakages is
  caught by the test aimed at it.
- **A run is declined rather than made to work**: a zero count, an offset that
  would wrap its segment, or any byte outside the window. The segment wrap is
  tested separately, in a segment based part way up memory, because on most
  hosts it coincides with the window bound.
- **Overlap needs nothing special**: the loops visit elements in the element
  path's order, so a forward `REP MOVSB` from `SI` to `SI+1` propagates one
  byte as hardware does. The word loop reads both bytes before writing,
  which matters only at a one-byte overlap.
- **All four loops walk pointers, not indexes**: indexed, `gcc -O3` turns the
  byte `STOS` into a `memset()` call - the same speed, but a libc link
  dependency the core does not otherwise have. The copy loops are safe for a
  second reason: the step is a runtime value, so the compiler cannot prove
  the ranges do not overlap. Specializing on direction would hand it that
  proof, and a `memcpy()` may copy in any order.
- A synthesized `mem*` call is not the operand-path defect above: there the
  issue was speed, here libc dependence.
- Each bulk run sits beside the iteration it replaces; both inline at `-O3`.
- **`YCPUPlanBulkStringRun()` stays out of line in flash**: `Y_HOT` is 0.00%
  for 296 bytes of SRAM, and `Y_ALWAYS_INLINE` 0.73% slower, though it makes
  the core 216 bytes smaller. It runs once per
  repeat, not per element - hot by name, not by traffic.
- **A run reports one write per code page to the decode cache**, which is all
  a generation change needs, and wraps the counter after 256 runs rather
  than 256 bytes. That moved the invariant without changing emulation:
  fewer flushes change where runs end, so the Enter answering DOS's date
  prompt lands at a different emulated time. With
  `Y_CPU_MAX_INSTRUCTIONS_PER_TICK` at 1 both sides give 2,328,015 /
  27,701,507. Reporting per byte restores the old invariant and costs 0.13%.

## The interrupt request hint

- **`YCPUConfig.interrupt_request_hint` is a `const bool*` read at every
  boundary with interrupts enabled**; while it reads false the acknowledge
  cycle - an indirect call that asks the PIC and is told nothing - is
  skipped. Worth **5.97% at `-O3`** and 4.17% at `-O2`.
- It points at `YPICState.has_unmasked_request`, `(irr & ~imr) != 0`.
  **Conservative, not exact**: it ignores priority and in-service, so it can
  be true when the PIC declines. **It may never be falsely false** - that
  strands an interrupt silently -
  `HintReadingFalseSuppressesTheAcknowledgeCycle` states the contract.
- `YPICUpdateUnmaskedRequest()` is the sole writer, called from all six sites
  that change `irr` or `imr`: `YPICInit()`, `YPICRaiseIRQ()`,
  `YPICLowerIRQ()`, ICW1, OCW1 and the acknowledge.
- **A pointer into the PIC's state, not a value handed over**, so a change is
  seen at the next instruction with nothing to synchronize.
- A dropped recompute leaves the flag conservatively true - a pure slowdown
  no behavior test catches. `interrupt_request_hint_test.cpp` covers it,
  comparing against `irr & ~imr` rather than literals. PIC tests set the mask
  through OCW1, as a guest does: assigning `imr` leaves the flag stale.
- A slave's request reaches the CPU through the master's cascade line, which
  `YPICRaiseIRQ()` raises by the ordinary path.
- A host that cannot promise the flag leaves it NULL and is asked every
  time, as `cpu_test.cpp`'s mocks and `CPUTestHelper` do.

## Runs of instructions

- **A tick from `YPlatformRun()` executes up to
  `Y_CPU_MAX_INSTRUCTIONS_PER_TICK` instructions back to back**, removing
  the per-tick round trip - `YPlatformTick()`'s deadline and stop checks and
  `YCPUTick()`'s prologue and epilogue. Worth **9.17% at `-O3`** and 9.74% at
  `-O2`.
- **With a decode cache, a run continues through straight-line block slots
  (`++entry`) and across taken branches**, decoding a new block on a miss; with
  no decode cache, a tick runs one instruction, and `max_run_cycles == 0`
  always runs one instruction (so the 8088 suite stays a one-instruction test).
- **`max_run_cycles` is the bound and the switch: zero runs exactly one
  instruction.** `YPlatformTick()` passes zero; `YPlatformRun()` passes the
  time to the next device deadline. It is an argument because it changes
  every tick.
- **The instruction cap only bounds how coarse a tick can be** when the next
  deadline is far; what it costs is `YPlatformRun()` overshooting by up to a
  run. It was 4, from straight-line runs averaging 3.65, but runs continue
  through taken branches into cached code. Measured in emulated MHz, which
  normalizes for each cap's own invariant: 2 gives 5.349, 4 5.554, 8 5.657, 16
  5.719, 32 5.746. **16 is where it stops paying** - 2.9% over 4, where 32
  adds 0.5% for twice the overshoot.
- **A run ends at whatever the end of a tick would have handled**, folded out
  of the per-instruction loop where possible (worth **+1.84% on RP2040** and
  **+2.49% on RP2350** on top of the form plumbing, with identical `dos-boot`
  counts):
  - Conditions invariant across a run - `TF` on entry, `max_run_cycles == 0`,
    `decode_cache == NULL`, `interrupt_request_hint == NULL`, or
    `*interrupt_request_hint == true` - are tested once before the loop and
    clamp the `uint32_t remaining` countdown to `1` (`uint32_t` rather than
    `uint8_t` avoids a `uxtb` + `cmp #0` per instruction, worth +0.24% on
    RP2040). While the hint reads false on entry, no non-port instruction in
    the run can raise an external IRQ because devices only advance between
    ticks.
  - Mid-run stop conditions (`has_pending_internal_interrupt`, `is_halted`,
    port instructions, and setting `TF` via `POPF`/`IRET`) cannot happen in
    specialised forms other than `YCPUFormPopf()` (which checks `TF` and
    returns `Y_CPU_STEP_STOP_RUN` when set); all other mid-run checks live in
    `YCPUExecuteGenericForm()` and report via `YCPUStepResult`
    (`Y_CPU_STEP_CONTINUE` / `Y_CPU_STEP_STOP_RUN` / `Y_CPU_STEP_INVALID`), so
    the loop tests one status code, `--remaining`, and
    `pending_cycles >= max_run_cycles`.
  - `YCPUDecodeBlock()` ends a block before any port instruction (and
    `YCPUInstructionEndsBlock()` ends a block after one), so straight-line
    `++entry` fall-through never lands on a port instruction and skips the port
    check; block entry (`entry == NULL`) still stops before a port instruction
    when `did_execute_instruction` is true.
  - `instruction_cs` and `instruction_ip` for `invalid_instruction` logging are
    recovered on the cold `Y_CPU_STEP_INVALID` path (`IP - instruction->size`),
    avoiding two live registers across every handler call.
- **A port access gets a tick to itself**: a run ends after one, since it can
  move the deadline, and does not continue into one, since a port handler
  calls `YPlatformSync()` and mid-run the clock lags the instructions already
  run - `IN AL, 0x40` two into a run reads a count two instructions stale.
  `IN` and `OUT` are 0xE4-0xE7 and 0xEC-0xEF, differing only in bit 3, so
  `(opcode & 0xF4) == 0xE4` matches exactly those. Two `& 0xF8` compares do
  not work: `0xE4 & 0xF8` is `0xE0`, so both arms are dead.
- **A host that needs to stop somewhere drives `YPlatformTick()`** and
  inspects between calls. The platform has no breakpoints or step mode.
- **Batching equals stepping**:
  `ABatchedRunIsIndistinguishableFromSteppingIt` compares tick count, retired
  count and registers exactly, with a program that accumulates PIT reads and
  puts a port read one instruction into a run.
- **`dos-boot` moved by 107 instructions and 1,266 cycles, none of it
  emulation**: with the cap at 1 the branch reproduces 2,328,015 /
  27,701,507. The overshoot moves where the harness's screen poll lands,
  and with it when the date prompt's Enter is pressed - the same effect as
  the poll interval itself, measured at 11,816 instructions.
- **Measure this loop against the base it lands on**: reporting the invalid
  instruction from a `Y_NOINLINE` helper was 10.7% at `-O2` on the first
  decode cache and a wash on the one that landed (0.12% better at `-O3`,
  0.25% worse at `-O2`), so the simpler locals stayed - the helper also
  relies on no handler touching CS or IP before rejecting. Hoisting
  `did_execute_instruction` out of the loop is neutral; GCC already does.

## Instruction counting

- The count is what the CPU ran; a halted tick retires nothing. It lives in
  the CPU because `YCPUTick()` knows which it did: 0.17% under callgrind,
  against 1.09% driven from `YPlatformTick()`.
- **Two `uint32_t` halves, not a `uint64_t`**, read by
  `YCPUNumInstructionsRetired()`. A 64-bit increment is eight instructions on a
  Cortex-M0+ in the hottest block; the low half is three, and the carry a
  branch not taken for 2^32 instructions. Worth **1.19% at `-O3`** for 16
  bytes. It must reach 64 bits: a running machine passes 2^32 in hours.
  `TheRetiredCountCarriesIntoItsHighHalf` starts just below the boundary.
- **Counting once per run does not pay**: 0.11%, and a constant budget 0.31%
  slower. A run averages 2.29 instructions (2,328,128 in 1,018,378 ticks), so
  moving work from per-instruction to per-tick has to clear that ratio.

## Arithmetic flags

- **ALU flag updates compute all modified flag bits with arithmetic and write
  `cpu->flags` in one masked store, with no branches**, via per-group helpers in
  `instructions_helpers.c` (`YCPUSetCommonFlags`, `YCPUSetFlagsAfterBoolean`,
  `YCPUSetFlagsAfterAdd`, `YCPUSetFlagsAfterInc`, `YCPUSetFlagsAfterSub`,
  `YCPUSetFlagsAfterDec`, `YCPUSetFlagsAfterShift`,
  `YCPUSetCarryAndOverflowFlags`). Worth **+5.20% on RP2040** (`5.651700s` vs
  `5.945434s`) and **+2.94% on RP2350** (`3.604859s` vs `3.710738s`), `dos-boot`
  at 250MHz, `-O3`, 640KB paged, with identical instruction and cycle counts
  (`2,397,216` / `28,668,651`).
- **Preconditions the formulas rely on**: `op1` and `op2` are zero-extended to
  `width` (which `YCPUOperandValue` guarantees, and `YCPUExecuteNeg()` keeps by
  using `YCPUFromOperand()` rather than sign-extending). That lets AF be
  `(op1 ^ op2 ^ result) & Y_CPU_AF` for both add and sub regardless of carry or
  borrow, SUB/SBB/CMP/NEG carry be `result >> 31`, ADD/ADC carry be bit 8 or 16
  of `result`, and `YCPUSetFlagsAfterBoolean()` test `result == 0` directly
  without masking to `width`.
- **Width shifts are computed from `width` in registers** (`(3u - width) << 3`
  to move the sign bit to bit 31, or `width << 3`), avoiding flash table loads
  from `YCPUSignBit[]` and `YCPUMaxValue[]`, and constant-folding where `width`
  is known at the call (`INC`/`DEC r16`, BCD/ASCII). Computing `shift = width <<
  3` with `mask = (0x100u << shift) - 1` measured 0.37% slower on RP2040
  (`5.6719s`) and 0.13% slower on RP2350 (`3.6174s`).
- **`YCPUParityFlag[256]` stays in flash.** Placing it in SRAM with `Y_HOT_DATA`
  cost 256 bytes of SRAM and measured slightly slower on both chips (0.08% on
  RP2040, 0.02% on RP2350). Replacing the table with the branchless `0x9669`
  nibble-mask formula was 0.14% faster on RP2350 (`3.6122s`) but 0.72% slower on
  RP2040 (`5.7123s`) and grew `core .text` on both chips.
- **The flag helpers stay unmarked and inline at `-O3`.** Forcing them out of
  line with `Y_HOT Y_NOINLINE` saved ~1.8KB of `core .text` but cost 1.13% on
  RP2040 (`5.7148s`) and 0.77% on RP2350 (`3.6402s`). Marking them
  `Y_ALWAYS_INLINE` was unnecessary at `-O3` (GCC already inlines every helper)
  and shifted unit-wide inlining decisions slightly worse on both chips
  (`5.6712s` on RP2040, `3.6172s` on RP2350).
- **Check `nm` after changing these helpers.** Because they inline into SRAM
  handlers, changing their size shifts GCC's unit-wide inlining budget across
  the core, so verify SRAM placement after touching them.
