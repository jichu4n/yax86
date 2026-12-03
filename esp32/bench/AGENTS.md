# esp32/bench - the ESP32-S3 benchmark harness

Runs `pico/bench`'s `dos-boot` workload on the ESP32-S3 of the LilyGO T-Deck
Plus (#215), to measure the core there before a runtime is built for it.
Read `pico/bench/AGENTS.md` for the workload; this file has what differs.

- A consumer of the core like `pico/bench`: `main/main.c` uses only the public
  interface. A standalone ESP-IDF project, pinned to **ESP-IDF v6.1.1**
  (Xtensa GCC 15.2.0). Figures compare only within one compiler version.
- **The invariant is `pico/bench`'s**: 640KB retires 2,397,746 instructions
  in 28,674,947 cycles whether it is paged or direct, and 128KB direct
  2,348,578 in 28,169,209. Both reproduce on the board and natively. When
  the core moves them, `pico/bench/AGENTS.md` has the new counts first.
- `esp32/common/yax86_hot.h` is force-included as the Pico's is, putting
  `Y_HOT` in IRAM and `Y_HOT_DATA` in DRAM. Data goes in DRAM, not IRAM:
  data read a byte at a time does not belong on the instruction bus.

## Building and running

```sh
export IDF_PATH=~/esp/esp-idf-v6.1.1
./esp32/bench/build.sh O3                     # build-esp32/psram-iram/O3
YAX86_ESP32_GUEST_MEMORY=sram ./esp32/bench/build.sh O3
YAX86_ESP32_HOT=flash ./esp32/bench/build.sh O3
./esp32/bench/run.ts --runs 3 build-esp32/psram-iram/O3
```

- **Guest memory**: `psram`, 640KB directly in the octal PSRAM through the
  data cache, a static `EXT_RAM_BSS_ATTR` array; or `sram`, 128KB in internal
  SRAM. The header's `guest_ram_external` checks where the array landed.
- **`-O3` is appended to `COMPILE_OPTIONS` after `project()`**, so it comes
  after the `-O2` that `CONFIG_COMPILER_OPTIMIZATION_PERF` puts on every
  component, ESP-IDF's included. Set before `project()` it lands ahead of the
  `-O2` and does nothing - check `compile_commands.json` after touching it.
- The run is a task pinned to the second core at the highest priority, the
  console's interrupt on the first, the task watchdog off. The firmware waits
  for `id=N cmd=run` before each run, so `run.ts --runs N` runs one flash N
  times and reports the spread and whether the counts matched.
- **Every line about a run carries its `id`, and `run.ts` takes only its
  own.** A capture that gives up leaves its request queued on the board, which
  runs it whenever it is free; without ids, the next capture reads that run's
  lines as its own. Abandoned test scripts once left eighteen queued, and the
  board ran them back to back.
- `YAX86_CORE_ROOT` names the checkout whose core is compiled in, as for
  `pico/bench`.
- **CI builds it, both layouts, and `esp32/tdeck`**, in the `esp32` job of
  `.github/workflows/build.yaml`, in the `espressif/idf` image of the pinned
  release. Moving to another ESP-IDF release means changing the image there
  as well as the version here, and measuring again.

## The USB Serial/JTAG port

The console is the S3's own USB Serial/JTAG, not TinyUSB, so esptool can
always reset the chip into its bootloader: the board is flashed with no
button pressed, whatever the last image did.

- **`run.ts` opens the port with Node's `fs`, through `pico/bench/serial.ts`,
  and that does not reset the chip**: the app keeps running, its run count
  carrying on. No npm package or Python is needed.
- **Setting DTR and RTS one at a time does reset it**: RTS drives reset and
  DTR the boot strap. pyserial with both lines preset low lowers them one
  after the other just after opening, which resets the chip - into the app if
  DTR is already low, into the ROM's download mode
  (`boot:0x0 (DOWNLOAD(USB/UART0))`) otherwise. `idf.py monitor` does this on
  purpose. `serialport`'s `set()` writes both in one `TIOCMSET`, which does
  not.
- **esptool leaves the chip with `--after watchdog-reset`.** Its RTS reset,
  `hard-reset`, left the chip in download mode with GPIO 0 high and the RTC
  force-download bit clear, waiting to be flashed; a watchdog reset resets the
  USB block too, and the app boots.
- The USB serial number is the chip's MAC; with more than one S3 attached,
  choose with `--serial` or `YAX86_ESP32_SERIAL`.
- **`esp32/common/serial.ts` finds an S3 and flashes it**, for `run.ts`,
  `esp32/tdeck/flash.ts` and `pico/picocalc/debug.ts`. It is kept apart from
  `pico/bench/serial.ts`'s Pico discovery, so that neither tool takes the
  other's board, or refuses to choose because both are attached.

## Current figures

ESP-IDF v6.1.1, GCC 15.2.0, 240MHz, flash QIO 80MHz, PSRAM octal 80MHz,
32KB instruction cache and 64KB data cache with 64-byte lines, `Y_HOT` in
IRAM, `-O3`, on a T-Deck Plus (ESP32-S3 v0.2), at #233's decode cache:

| guest memory | seconds | emulated MHz | MIPS | vs a real 8088 | spread |
| --- | --- | --- | --- | --- | --- |
| 640KB PSRAM | **3.117978** | **9.197** | **0.769** | **192.8%** | 0.013%, three runs |
| 128KB SRAM | 3.063710 | 9.194 | 0.767 | 192.8% | one run |

- #233's decode cache made the 640KB boot 4.4% faster here, from 3.255074
  seconds. The core's `.text` is 105,438 bytes.

Measured before #233, each against the others in its set, three runs each
but the last:

| layout | seconds | emulated MHz | MIPS | vs a real 8088 | spread |
| --- | --- | --- | --- | --- | --- |
| 640KB PSRAM, `Y_HOT` in IRAM, `-O3` | **3.257892** | **8.800** | **0.736** | **184.5%** | 0.012% |
| 640KB PSRAM, all in flash, `-O3` | 3.256602 | 8.803 | 0.736 | 184.6% | 0.005% |
| 640KB PSRAM, `Y_HOT` in IRAM, `-O2` | 3.514449 | 8.157 | 0.682 | 171.0% | 0.011% |
| 128KB SRAM, `Y_HOT` in IRAM, `-O3` | 3.191683 | 8.824 | 0.736 | 185.0% | one run |

- **Guest RAM in PSRAM costs `dos-boot` nothing measurable**: the same MIPS
  either way, the data cache holding what the boot touches. No pager is
  needed for this workload. It touches little memory, so the PicoCalc's
  longer workloads (`pico/bench/AGENTS.md`, "PicoCalc workloads") are the
  test that remains, once there is a runtime to run them.
- **`Y_HOT` in IRAM is worth nothing here**: all in flash was 0.04% faster,
  the hot path running from the 32KB instruction cache as fast as from IRAM.
  This is with nothing else running; display and SD traffic, sharing the
  caches and the MSPI bus, may change it.
- `-O3` was 7.9% faster than `-O2`.
- Against the Pico 2's 3.584092 seconds at 250MHz, 640KB paged, also before
  #233 (`pico/bench/AGENTS.md`, a cross-check rather than a baseline: another
  compiler), the S3 was 10.0% faster.
