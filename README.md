# yax86

Zero-dependency, minimal footprint IBM PC/XT emulator.

- **Maximum portability**: Single freestanding C99 header. Zero libc or external library dependencies.
- **Minimal footprint**: Matches real 8088 speed on Raspberry Pi Pico (RP2040, 264 KB SRAM), with only ~20 KB runtime memory overhead.
- **High fidelity**: Emulates 8086/8088 CPU (verified against [SingleStepTests/8088](https://github.com/SingleStepTests/8088)) and standard PC/XT peripherals. Runs MS-DOS 5.0 and classic DOS software like Microsoft Word 5.5, Turbo Pascal and QuickBASIC.

---

## Core

The emulator core ships as an stb-style single C99 header, [`core/yax86_core.h`](core/yax86_core.h).

- **Single header, modular internals**: Define `YAX86_IMPLEMENTATION` in one translation unit. Clean `Y`/`Y_` namespace, no mutable global state, and decoupled hardware modules.
- **Freestanding C99**: Zero dependencies on OS, libc or external libraries. I/O and memory connect through callbacks and pointers.
- **Minimal footprint**: Requires only ~20 KB of memory overhead and ~100 KB of flash ROM for code and compiled-in ROMs. No dynamic memory allocation.
- **Emulated hardware**: 8086/8088 CPU, CGA and MDA video, FDD (360 KB to 1.44 MB), XT-IDE HDD, PC speaker.

---

## Ports

### ClockworkPi PicoCalc (Pico / Pico 2)

Firmware in [`pico/picocalc/`](pico/picocalc/) for the [ClockworkPi PicoCalc](https://github.com/clockworkpi/PicoCalc):

- **640 KB RAM**: Supports up to 640 KB of emulated guest RAM on both Pico (RP2040) and Pico 2 (RP2350) via PSRAM paging.
- **MDA & CGA graphics**: 80 column text and scaled CGA graphics.
- **VM launcher & menu**: Manage multiple SD-card VMs (or boot a built-in MS-DOS 3.30 floppy with no card), and press `Shift+Shift` in-VM to swap floppies or toggle speed.
- **Peripherals**: Keyboard and speaker support.
- **USB file transfer mode**: Mount a specific floppy / hard disk image or the whole SD card on a computer connected via the Pico's USB port.

#### Performance at 250 MHz (default)

Max emulated CPU speed as percentage of real 8088 @ 4.77 MHz in PC/XT:

| Workload                                            | Pico (RP2040)     | Pico 2 (RP2350)   |
| --------------------------------------------------- | ----------------- | ----------------- |
| **MS-DOS boot**                                     | **130%** (128 KB) | **202%** (384 KB) |
| **MS-DOS boot (640 KB paged)**                      | **102.5%**        | **163.3%**        |
| **Real DOS apps** _(Turbo C++, Pascal, QuickBASIC)_ | **~78%**          | **~148%**         |

#### Building and Flashing

Requires the [Pico SDK](https://github.com/raspberrypi/pico-sdk) and `arm-none-eabi-gcc`:

```sh
PICO_SDK_PATH=/path/to/pico-sdk ./pico/picocalc/build.sh pico    # RP2040
PICO_SDK_PATH=/path/to/pico-sdk ./pico/picocalc/build.sh pico2   # RP2350
```

Flash the generated UF2 (`build-pico/picocalc/yax86_picocalc.uf2` or `build-pico2/picocalc/yax86_picocalc.uf2`) via BOOTSEL or `picotool`.

---

## SDL3 / WebAssembly

[`sdl/`](sdl/) provides a lightweight SDL3 runtime (native Linux/macOS and Emscripten/WebAssembly) primarily for local development and testing.

```sh
./tools/build.sh                                       # Native SDL3 + core tests + Emscripten WASM
./tools/run-tests.sh                                   # Unit tests, unbundled C99, symbol & namespace checks
./tools/download-cpu-hardware-tests.sh                 # Optional: fetch SingleStepTests/8088 suite (~480 MB)

./build-native/sdl/yax86_sdl                           # Boot bundled MS-DOS 3.30 floppy (CGA)
./build-native/sdl/yax86_sdl --mda --speed 4x          # MDA adapter at 4x speed
./build-native/sdl/yax86_sdl disk.img --hdd hdd.img    # Custom floppy & 10 MB hard disk
```

---

## Code Structure

| Path                               | Description                                                             |
| ---------------------------------- | ----------------------------------------------------------------------- |
| [`core/`](core/)                   | Single-header C99 core (`yax86_core.h`), module sources, and unit tests |
| [`pico/picocalc/`](pico/picocalc/) | ClockworkPi PicoCalc firmware (RP2040 and RP2350)                       |
| [`pico/bench/`](pico/bench/)       | Pico benchmark harness and profiler                                     |
| [`pico/common/`](pico/common/)     | Shared Pico drivers (PSRAM, demand pager, hot-path placement)           |
| [`sdl/`](sdl/)                     | SDL3 runtime for desktop and WebAssembly development                    |
| [`tools/`](tools/)                 | Build, test, and verification scripts                                   |
| [`resources/`](resources/)         | Bundled MS-DOS 3.30 boot image, FatFs archive, and docs                 |

---

## Credits

- [GLaBIOS](https://github.com/640-KB/GLaBIOS) (`0.2.5`, `ARCH_EMU`) - PC/XT BIOS
- [XTIDE Universal BIOS](https://www.xtideuniversalbios.org/) (`r631`) - Hard disk option ROM
- [Multi-Floppy BIOS Extension](https://github.com/skiselev/floppy_bios) (`2.7`, Sergey Kiselev) - Floppy option ROM
- [FatFs](http://elm-chan.org/fsw/ff/) (`R0.16`) - FAT filesystem used by the PicoCalc port
- [SingleStepTests/8088](https://github.com/SingleStepTests/8088) - Hardware-captured 8088 CPU test suite
