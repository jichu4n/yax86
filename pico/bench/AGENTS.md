# pico/bench - the Pico benchmark harness

Builds an image that runs the core on a Raspberry Pi Pico (RP2040) or Pico 2
(RP2350) and reports how fast it went. The RP2040 is the reference board the
emulator is tuned against, and it is not a small desktop - see "Performance
work" in the root `AGENTS.md` for what a performance PR reports and why.

- It is a consumer of the core: `src/main.c` uses only the public interface,
  and nothing in `core` knows it exists.
- **CI builds `pico/bench` and `pico/picocalc` for both boards**, in the `pico`
  job of `.github/workflows/build.yaml`: their `build.sh` for `pico` and
  `pico2` against the Pico SDK and xPack ARM GCC releases pinned there. It
  catches a change to the core's interface or to
  `core/tools/generate-rom-data-files.ts` that breaks either target. It only
  builds them - nothing runs without a board - so a change that touches either
  still needs a run on hardware.
- A standalone CMake project, because the top level builds native code that
  does not cross-compile, and the Pico SDK must own the toolchain from before
  `project()`.

## The dos-boot workload and its invariant

- One workload, `dos-boot`: power on, let GLaBIOS POST, boot MS-DOS 3.30 from
  the floppy in `resources`, and stop at the `A>` prompt, pressing Enter at
  DOS's date and time questions by watching the CGA text buffer. The whole
  machine - CPU, PIT, PIC, video, FDC - running what the BIOS and DOS do, so
  it compares only against another yax86 build.
- **Guest memory is laid out as `pico/picocalc` lays it out**, by whether
  the PicoCalc's PSRAM answers at startup
  (`pico/common/boards/<board>/yax86_pico.h`). One image runs both ways:

  | board | guest memory | header |
  | --- | --- | --- |
  | a Pico or Pico 2 in a PicoCalc | 640KB, all paged through the PSRAM with 128KB (`pico`) or 384KB (`pico2`) of SRAM frames | `paging=true guest_ram_kb=640` |
  | a bare Pico | 128KB held directly in SRAM | `paging=false guest_ram_kb=128` |
  | a bare Pico 2 | 384KB held directly in SRAM | `paging=false guest_ram_kb=384` |

- **It is deterministic, with an invariant for each layout, every run, at
  every level**: paged, 2,397,746 retired instructions and 28,674,947
  emulated cycles; direct at 128KB (`pico`), 2,348,578 and 28,169,209; direct
  at 384KB (`pico2`), 2,396,874 and 28,672,427. The BIOS tests and DOS sizes
  more memory at larger layouts. If any count moves, behaviour changed and the
  times are not comparable.
- **After the result come `psram`**, its state and `serial_hz`, which say
  which rate it ran at or why a run did not page, **and `paging`**: the
  pager's counts, which follow from the guest and repeat run to run, and
  `fault_us`, the time spent in the fault handler. At 640KB the boot
  zero-fills every page once as the BIOS tests it, 2,560 of them, and writes
  back 2,574 at 128KB of frames or 1,407 at 384KB.
- The floppy is compiled into flash by the ROM generator, generated into the
  build directory rather than committed - at 360KB it is megabytes of C.
  Guest writes are discarded; nothing on the way to the prompt writes.
- The DOS idle skip is off: the run stops where DOS starts idling, and off
  keeps the workload a measure of executing instructions.

## Building and running

Needs `PICO_SDK_PATH` and an `arm-none-eabi` toolchain. `build.sh` takes the
board (`pico` for the RP2040 into `build-pico/<level>`, `pico2` for the RP2350
into `build-pico2/<level>`, with no default) and prints the image's flash and
SRAM:

```sh
./pico/bench/build.sh pico                                    # -O3, pico
YAX86_PICO_SYS_CLK_KHZ=250000 ./pico/bench/build.sh pico O3   # what a PR reports
YAX86_PICO_SYS_CLK_KHZ=250000 ./pico/bench/build.sh pico2 O3  # Pico 2 at 250MHz
./pico/bench/run.ts build-pico/O3/yax86_pico_bench.uf2 --out capture.txt
```

- **`build.sh` requires `pico` or `pico2` as its first argument, and CMake
  requires `-DYAX86_PICO_BOARD=pico|pico2`**: `pico` maps to `rp2040` / `pico`,
  `pico2` maps to `rp2350-arm-s` / `pico2`, and anything else is rejected. The
  `header` line's `target` field records the SDK's `PICO_PLATFORM_STRING`
  (`rp2040` or `rp2350-arm-s`); on `pico2`, a `chip` line after `header` logs
  the RP2350's stepping, core voltage, and `qmi_hw->m[0].timing` before and
  after the clock change with the resulting flash clock.
- **Guard chip-specific code with the chip it needs**: `#if PICO_RP2350` for
  code that exists only on the RP2350, such as the QMI, POWMAN and
  `rp2350_rom_version()`, and `#if PICO_RP2040 ... #else` only where each board
  takes a branch. The SDK defines just the built chip's macro, so the other
  reads as 0; `!PICO_RP2040` is also true on the SDK's `host` platform, which
  has none of the RP2350's hardware. This holds in `pico/common` and
  `pico/picocalc` too.
- **`run.ts` reboots the board into BOOTSEL with `picotool`, loads the image
  and captures what it prints**, exiting non-zero if the run did not finish;
  `--no-flash` captures from a board already running. With more than one board
  connected, choose one by USB serial number with `--serial <serial>` or
  `YAX86_PICO_SERIAL` (passed to `picotool` as `--ser`); with no serial given
  and more than one board connected, `run.ts` refuses and lists each board's
  serial and chip (`RP2040` or `RP2350`), while a single board needs no flag.
  The output is logfmt (`core/AGENTS.md`): the bench's header and result are
  shown as tables, with seconds, emulated MHz, MIPS and "vs a real 8088"
  worked out from the result's integers. `--out` saves the lines as they came,
  `--json` prints each as JSON. The run is over at `event=done` - for the
  PicoCalc, once a VM boots and answers the `report` command `run.ts` sends
  then, so its card must not have `boot_delay=never`. To pull a figure from a
  capture: `grep -o 'elapsed_us=[0-9]*' capture.txt`.
- `pico/common/serial.ts` discovers Pico boards, resolves a board's port by USB
  serial, and flashes them; `shared/serial.ts` opens the serial port;
  `shared/logfmt.ts` reads and writes lines, for `run.ts`, `symbolize.ts` and
  `tools/debug.ts`; `shared/bench-output.ts` renders the tables.
- **`YAX86_CORE_ROOT` names the checkout whose `core` is compiled in**, which
  is how a branch and its baseline are measured with one harness:
  ```sh
  git worktree add ~/Scratch/yax86-baseline <commit>
  YAX86_CORE_ROOT=~/Scratch/yax86-baseline ./pico/bench/build.sh pico O2 O3
  ```
  The harness uses the core's public names and `Y_HOT`, so a baseline from
  before the `Y` namespace is built from its own checkout, harness and all.

Notes on the machinery:

- **Open the serial port exactly once.** The firmware waits for DTR before
  printing, and every open asserts it, so a separate `stty` first would start
  the run before a reader attached. `shared/serial.ts` wraps the descriptor it
  holds in a `tty.ReadStream` and calls `setRawMode()` on that.
  `pico/common/serial.ts` discovers Pico boards from USB metadata (sysfs
  `/sys/bus/usb/devices` on Linux, `ioreg` on macOS) matching Raspberry Pi's
  VID (`0x2e8a`) and RP2040/RP2350 CDC and BOOTSEL PIDs, rather than
  hard-coding `/dev/ttyACM*` or `/dev/cu.usbmodem*`, since a board's port node
  changes across flashes and resets while its USB serial does not. On macOS it
  opens the `cu.` callout device (`IOCalloutDevice`): the `tty.` one waits in
  `open()` for carrier detect. Because an RP2040 in BOOTSEL mode exposes a
  fixed bootrom USB serial rather than its flash unique ID,
  `pico/common/serial.ts` asks `picotool info -d` for its flash ID when listing
  multiple boards. The macOS `ioreg` path has not yet been tested on Mac
  hardware; when discovery finds no boards and no serial was given,
  `waitForPort()` falls back to a single `/dev/cu.usbmodem*` (or
  `/dev/ttyACM*`) node so single-board use keeps working.
- A build directory reused across core roots keeps an object per root, CMake
  naming objects by absolute source path; `build.sh` spells the path out so
  `core_text` is always the core just built.
- **`pico/common/yax86_hot.h` is force-included** and defines `Y_HOT` to
  `__not_in_flash()`, so the core knows nothing of the target and older cores
  are unaffected. It is shared with `pico/picocalc`, so the benchmark measures
  the placement the runtime ships: a drifted copy would cost the 1.59x
  silently.
- The level goes through `CMAKE_C_FLAGS_RELEASE`, so the SDK and C library
  build the same way: what is measured is a whole image in the XIP cache.
- `build.sh` is bash because it runs `cmake` in a loop. Anything that parses
  is erasable ESM TypeScript executed directly by Node 22.18+ using only the
  standard library - there is no `package.json` or `tsconfig.json` in the
  repository, and nothing should need one.
- The size columns come from `image-size.ts`, which reads the ELF headers
  directly: parsing `readelf` needs awk's GNU-only `strtonum()`, which leaves
  empty columns under mawk and BSD awk. It matches `arm-none-eabi-size`'s
  text column exactly, which is what `core_text` has always been.

## Current figures

GCC 16.2.0, SDK 2.3.1, picotool 2.3.1, 250MHz, `-O3`, hot path in SRAM, on a
PicoCalc's Pico 2 (RP2350 A2, 384KB of SRAM frames), at #200:

| guest memory | seconds | emulated MHz | MIPS | vs a real 8088 | image flash | image SRAM | core `.text` |
| ------------ | ------- | ------------ | ---- | -------------- | ----------- | ---------- | ------------ |
| 640KB paged | **3.584092** | **7.791** | **0.657** | **163.3%** | 468,484 | 458,992 | 88,853 |
| 384KB direct | 2.902128 | 9.635 | 0.812 | 202.0% | 468,484 | 458,992 | 88,853 |

- At the Pico 2's stock 150MHz (PSRAM off, flash at 75MHz), 384KB direct runs
  in 4.800739 seconds (5.824 MHz, 0.491 MIPS, 122.1% of a real 8088).
- Paging with 384KB of SRAM frames costs the Pico 2's boot 24%, with 0.07
  seconds in the fault handler (against 3.688149 seconds and 0.13 seconds in
  faults with 128KB of frames).

GCC 16.2.0, SDK 2.3.0, picotool 2.3.1, 250MHz, `-O3`, hot path in SRAM, on a
PicoCalc's Pico, at #153:

| guest memory | seconds | emulated MHz | MIPS | vs a real 8088 | image flash | image SRAM | core `.text` |
| ------------ | ------- | ------------ | ---- | -------------- | ----------- | ---------- | ------------ |
| 640KB paged | **5.711675** | **4.889** | **0.412** | **102.5%** | 477,060 | 196,968 | 90,124 |
| 128KB direct | 4.466556 | 6.203 | 0.521 | 130.0% | 477,060 | 196,968 | 90,124 |

- The direct rows were measured by building the same image with paging
  turned off at startup, the layout a bare Pico gets.
- **Paging costs the boot 28%**: every data access goes through the paged
  lookup (`core/AGENTS.md`, paged memory), and the 640KB boot runs 1.1%
  more instructions, with 0.13 seconds in the fault handler.

At #89, 128K of guest RAM, GCC 16.2.0, SDK 2.3.0, picotool 2.3.0:

| level | seconds | emulated MHz | MIPS | vs a real 8088 | image flash | image SRAM | core `.text` |
| ----- | ------- | ------------ | ---- | -------------- | ----------- | ---------- | ------------ |
| `-O3` | **4.723184** | **5.865** | **0.493** | **123.0%** | 471,420 | 179,860 | 84,411 |

- **A snapshot to sanity-check against, not a baseline.** The seconds go out
  of date with every optimization, and **the compiler moves them as much as a
  change does** - the same commit is 1.3% faster under GCC 16.2.0 than 16.1.0.
  Record the version, and rebuild a baseline rather than compare across one.
- `-Os` is not reported - nothing ships at it - though `build.sh` accepts it.
  It is the slowest level by a wide margin, and the one `Y_HOT` hurts.
- **The XIP cache can reorder the levels**: with the core all in flash, `-O2`
  was slowest and `-Os` beat it by 6%, the cache rewarding a small image.
  With the hot path in SRAM the usual order returns.
- Flash is mostly the 360KB floppy; the code is under 110KB. `core_text`
  includes about 32KB of constant data - ROMs, fonts, the opcode table.
- **`stack_peak`** is how deep the stack got, interrupt frames included:
  unused stack is painted `0x5A5A5A5A` from `main`'s frame and searched
  afterwards, costing nothing during the run. Roughly 700-970 bytes on `pico`
  and 1,070-1,330 on `pico2` of a 4KB bank, varying between runs with where
  interrupts land - a bound with room to spare, not a figure to compare.
- **Guest memory and the stack cannot collide**: guest RAM is in the main SRAM
  bank (256KB on `pico`, 512KB on `pico2`), the stack in SCRATCH_Y's own 4KB,
  with SCRATCH_X and unused heap (`__HeapLimit` less `__end__`: about 66KB on
  both `pico` at 128KB of guest SRAM and `pico2` at 384KB) between. The heap
  grows away from guest RAM.

## PicoCalc workloads

`dos-boot` boots and stops. What the PicoCalc's paging costs a program that
runs for minutes is measured with the runtime itself, by scripts that
`tools/debug.ts` types into a VM over USB:

```sh
./tools/debug.ts run pico/bench/workloads/bench.txt --timeout 600
./tools/debug.ts run pico/bench/workloads/word.txt --timeout 900
```

- **`workloads/bench.txt` runs from the VM `BENCH`'s `A>` prompt, and
  `workloads/word.txt` from `WORD`'s**: a 10MB hard disk each, made with
  mtools as in `pico/picocalc/AGENTS.md`, "The SD card", holding Turbo C++
  1.01, Turbo Pascal 7.01, QuickBASIC 4.5 and QBasic, and Word 5.5's Setup
  files. They are commercial software, so not in the repository. Each
  command runs from `CLS`, between `report`s. Between two reports, a
  command's processor time is the change in the `pacing` group's `real_us`
  less `waited_us` and `paused_us`, and its time in faults the change in
  the `paging` group's `fault_us`.
- On the PicoCalc at 250MHz, on a Pico with 128KB of SRAM frames (#145) and a
  Pico 2 with 384KB:

  | command | Pico processor time | Pico faults | Pico 2 processor time | Pico 2 faults |
  | --- | --- | --- | --- | --- |
  | `TCC` compiling and linking a 40-line program | 18.8s | 1.9% | 10.5s | 1.0% |
  | running it | 7.0s | 0.1% | 3.7s | 0.1% |
  | `TPC /B BREAKOUT`, six units | 11.3s | 0.5% | 6.5s | 0.1% |
  | `TPC QSORT` | 2.2s | 2.5% | 1.2s | 0.0% |
  | `BC QCARDS.BAS` | 32.1s | 0.3% | 18.0s | 0.0% |
  | `LINK QCARDS` | 26.7s | 0.5% | 14.4s | 0.0% |
  | `QBASIC /RUN`, arrays and strings | 81.7s | 0.4% | 41.1s | 0.0% |
  | Word 5.5's Setup, decompressing 3MB, with the script's pauses at each screen | 561.4s | 0.1% | 333.9s | 0.0% |
  | Word: typing, a spell check, Save As, opening README.DOC and 40 Page Downs | 83.5s | 1.3% | 54.1s | 0.7% |

  The first seven are "the seven commands" elsewhere. On a Pico they run at
  67% to 121% of a real PC/XT, 78% together; on a Pico 2, 133% to 227%, 148%
  together. With 384KB of SRAM frames on a Pico 2, the seven commands spend
  0.14% of processor time in faults (down from 1.06% at 128KB and 0.42% at
  256KB) and the Word session 0.67% (down from 1.98% at 128KB and 0.95% at
  256KB) - see "Paging guest RAM" in `pico/picocalc/AGENTS.md`.
- **A run's disk changes the next run**: the compilers leave their output,
  and Word's Setup records the name typed on its own files and skips asking
  next time. `workloads/word.txt` deletes `C:\WORD` after; a second run of
  Setup needs its two name screens' steps taken out.
- **Set `display_timeout=0` (`Never`) before `workloads/word.txt`**: Setup
  decompresses files for more than two minutes with no keys pressed, so the
  default 120-second display timeout turns the panel off mid-install and
  swallows the next key on wake.

## Timing discipline

- **Nothing is printed during a run**: host I/O costs orders of magnitude
  more than an instruction. The UART is off, and results wait in RAM.
- Everything printed is an integer, so no float formatting is linked;
  cycles per microsecond is emulated MHz, instructions per microsecond MIPS.
- **The harness logs through the core's logger**, as module `bench` at
  `info`. The machine has its own configuration at `error`, since the core's
  warnings come in numbers during a boot and would be I/O in the run.
- **The harness's code sits ahead of the core's in flash**, so code added to
  the harness moves every core function that runs from flash. Moving logs
  into the harness shifted it 4,464 bytes and cost 0.26%, with the core
  identical. Across a harness change, rebuild the baseline.
- **`PaintStack()` is never inlined**: inlined into `main()` it paints
  `main()`'s own frame, the board faults with the watchdog disarmed, and has
  to be unplugged.
- USB servicing runs from a timer interrupt and costs every build the same.
- The run goes through `YPlatformRun()` in batches, as an application drives
  it; the core counts retired instructions itself. An invalid opcode does not
  stop the run - an 8088 has no invalid opcode exception.

## Overclocking

- `YAX86_PICO_SYS_CLK_KHZ` raises the clock **after USB is up**: a clock the
  chip cannot take hangs it, and a hang before enumeration leaves only the
  BOOTSEL button.
- **Do not raise the clock past 400MHz** - a standing instruction, not a
  technical limit. **250MHz is the overclock PRs report at.**
- A watchdog turns a hang into a reboot, which lands in `main` with a marker
  saying not to try that clock again. `watchdog_caused_reboot()` alone proves
  nothing - `picotool` reboots through the watchdog too. The marker is in
  `__uninitialized_ram`, surviving a reset but not power, and is set only
  across the window where a hang can happen.
- On `pico2`, POWMAN keeps a raised core voltage across watchdog and BOOTSEL
  resets, returning to 1.10V only when power is lost, so `vreg_before_mv` in a
  capture reflects what the previous boot set unless the board was power-cycled.
- **`PICO_FLASH_SPI_CLKDIV` rises with the clock**, or the flash is
  overclocked by the same factor, keeping flash at or below its stock rate
  (62.5MHz on `pico`, 75MHz on `pico2`). It must be an
  `add_compile_definitions()` **before** `pico_sdk_init()`: it goes into the
  second stage XIP setup, an SDK target `target_compile_definitions` never
  reaches. Set on the firmware target it does nothing, and the hang looks
  exactly like an unstable overclock. On `pico2`, `PICO_EMBED_XIP_SETUP=1` is
  set alongside it so `crt0` embeds and runs `boot2` rather than leaving the
  RP2350 bootrom's fallback XIP timing in place.

## Profiling

- `YAX86_PICO_PROFILE=1` builds in a sampling profiler: a 50kHz timer records
  the interrupted PC into a histogram, dumped as addresses, and
  `symbolize.ts` names them.
  ```sh
  YAX86_PICO_PROFILE=1 ./pico/bench/build.sh pico O3
  ./pico/bench/run.ts build-pico/O3/yax86_pico_bench.uf2 --out capture.txt
  ./pico/bench/symbolize.ts build-pico/O3/yax86_pico_bench.elf capture.txt
  ```
- **Symbolize against the ELF that produced the capture.** Another build's
  addresses do not fail - they give a plausible ranking of functions the run
  never executed.
- It costs a little over a percent and 32KB of SRAM on `pico` (48KB on
  `pico2`): off by default, and **never on in a timing run**. It says where
  time went, not how much.
- SRAM is bucketed at 16 bytes and flash at 128, so below the top few flash
  entries a bucket can be credited to the wrong function. Verify the tail
  before acting on it.
