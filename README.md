# yax86

yax86 is a portable, low-footprint IBM PC/XT emulator in a single freestanding C99 header:

- **Portable and self-contained**: No standard library calls, no OS assumptions, and callback-driven host I/O.
- **Minimal footprint**: ~18 KB of RAM overhead on ARM Cortex-M0+ with zero dynamic memory allocation.
- **Fast on tiny hardware**: Runs bare-metal on a Raspberry Pi Pico (RP2040, 264 KB SRAM) at real 8088 speed, and well past it on a Pico 2 (RP2350).
- **Hardware-level fidelity**: Emulates real PC/XT peripherals and BIOS/option ROMs, with a CPU tested against ~3 million real 8088 traces from [SingleStepTests/8088](https://github.com/SingleStepTests/8088). Boots unmodified MS-DOS 3.3 and 5.0 and runs classic DOS software in real time.

---

## The Core (`core/yax86_core.h`)

The emulator ships as an stb-style single header, [`core/yax86_core.h`](core/yax86_core.h) (individual module headers such as [`core/cpu.h`](core/cpu.h) and [`core/video.h`](core/video.h) are also available).

- **Single header, modular internals**: Define `YAX86_IMPLEMENTATION` in one translation unit. Clean `Y`/`Y_` namespace, no mutable global state, and decoupled hardware modules.
- **Freestanding C99**: Zero libc calls and zero `malloc`/`free`. Disks, video, keyboard, speaker, and external memory connect through callbacks.
- **Minimal overhead**: ~18 KB of RAM overhead on ARM Cortex-M0+ (zero static mutable RAM, zero heap) and ~100 KB of flash (code and compiled-in ROMs). Guest RAM (64–640 KB, plus 4–16 KB VRAM) is host-supplied, either directly or demand-paged.
- **Emulated hardware**: 8086/8088 CPU, 8259A PIC, 8253 PIT, 8255A PPI, 8237A DMA, CGA and MDA video, µPD765 FDC (360 KB to 1.44 MB), XT-IDE hard disk (2× 10 MB), PC speaker, and compiled-in GLaBIOS, Multi-Floppy BIOS, and XTIDE ROMs.
- **MCU-friendly**: Built-in demand paging for 640 KB RAM on small-SRAM targets, hot-path placement hooks (`Y_HOT`) for flash-backed chips, dirty-region video streaming (no host framebuffer needed), and variable CPU speed (4.77 MHz up to 64×).

### Embedding

```c
#define YAX86_IMPLEMENTATION
#include "core/yax86_core.h"

static uint8_t guest_ram[128 * 1024];
static uint8_t vram[Y_VIDEO_CGA_VRAM_SIZE];
// Zero-initialized platform state.
static YPlatformState platform;

int main(void) {
  platform.config.direct_memory = guest_ram;
  platform.config.direct_memory_size = sizeof(guest_ram);
  platform.config.vram = vram;
  platform.config.video_adapter = Y_VIDEO_ADAPTER_CGA;

  if (!YPlatformInit(&platform)) {
    return 1;
  }

  // Wire up disk, video, keyboard, and speaker callbacks, then run ~10ms batches:
  YPlatformRun(&platform, 48000);
  return 0;
}
```

---

## Hardware Ports

### ClockworkPi PicoCalc (Pico / Pico 2)

[`pico/picocalc/`](pico/picocalc/) turns the [ClockworkPi PicoCalc](https://github.com/clockworkpi/PicoCalc) into a pocket IBM PC/XT on either a **Raspberry Pi Pico (RP2040)** or **Pico 2 (RP2350)**.

- **Full 640 KB RAM**: Demand-pages conventional memory through the onboard PSRAM (smaller VMs run directly in SRAM).
- **Readable 80×25 text and CGA graphics**: Four selectable 4×10 fonts fit 80 columns natively across the 320×320 screen, alongside scaled CGA graphics and a drive/battery status bar.
- **On-device VM launcher**: Create, configure, clone, and delete SD-card VMs (RAM size, CGA/MDA, `4.77 MHz` or `Max` speed, floppies, and 10 MB hard disks), or boot a built-in MS-DOS 3.30 floppy with no card.
- **In-VM menu and USB file transfer**: Press `Shift+Shift` to swap floppies, toggle speed, or reset. Export the SD card or individual disk images over USB Mass Storage to copy DOS software from a PC without removing the card.
- **Keyboard and audio**: Full PC/XT keyboard mapping and PC speaker output on the built-in speakers.

#### Performance (at 250 MHz)

| Workload | Pico (RP2040) | Pico 2 (RP2350) |
| --- | --- | --- |
| **MS-DOS boot (640 KB paged)** | **102.5%** of real 8088 | **163.3%** of real 8088 |
| **MS-DOS boot (direct SRAM)** | **130%** (128 KB) | **202%** (384 KB) |
| **Real DOS apps** *(Turbo C++, Pascal, QuickBASIC)* | **~78%** of real PC/XT | **~148%** of real PC/XT |

#### Building and Flashing

Requires the [Pico SDK](https://github.com/raspberrypi/pico-sdk) and `arm-none-eabi-gcc`:

```sh
PICO_SDK_PATH=/path/to/pico-sdk ./pico/picocalc/build.sh pico    # RP2040
PICO_SDK_PATH=/path/to/pico-sdk ./pico/picocalc/build.sh pico2   # RP2350
```

Flash the generated UF2 (`build-pico/picocalc/yax86_picocalc.uf2` or `build-pico2/picocalc/yax86_picocalc.uf2`) via BOOTSEL or `picotool`. Back up ClockworkPi's factory firmware first (`picotool save -a factory-flash.bin`); see [`pico/picocalc/AGENTS.md`](pico/picocalc/AGENTS.md) for SD card setup and configuration details.

---

## Development & Testing (SDL3 / WebAssembly)

[`sdl/`](sdl/) provides a lightweight SDL3 runtime (native Linux/macOS and Emscripten/WebAssembly) primarily for local development, debugging, and automated testing.

```sh
./tools/build.sh                                       # Native SDL3 + core tests + Emscripten WASM
./tools/run-tests.sh                                   # Unit tests, unbundled C99, symbol & namespace checks
./tools/download-cpu-hardware-tests.sh                 # Optional: fetch SingleStepTests/8088 suite (~480 MB)

./build-native/sdl/yax86_sdl                           # Boot bundled MS-DOS 3.30 floppy (CGA)
./build-native/sdl/yax86_sdl --mda --speed 4x          # MDA adapter at 4x speed
./build-native/sdl/yax86_sdl disk.img --hdd hdd.img    # Custom floppy & 10 MB hard disk
```

---

## Repository Layout

| Path | Description |
| --- | --- |
| [`core/`](core/) | Single-header C99 core (`yax86_core.h`), module sources, and unit tests |
| [`pico/picocalc/`](pico/picocalc/) | ClockworkPi PicoCalc firmware (RP2040 and RP2350) |
| [`pico/bench/`](pico/bench/) | On-target Pico benchmark harness and profiler |
| [`pico/common/`](pico/common/) | Shared Pico drivers (PSRAM, demand pager, hot-path placement) |
| [`sdl/`](sdl/) | SDL3 runtime for desktop and WebAssembly development |
| [`tools/`](tools/) | Build, test, and verification scripts |
| [`resources/`](resources/) | Bundled MS-DOS 3.30 boot image, FatFs archive, and docs |

---

## Credits

- [GLaBIOS](https://github.com/640-KB/GLaBIOS) (`0.2.5`, `ARCH_EMU`) - PC/XT BIOS
- [XTIDE Universal BIOS](https://www.xtideuniversalbios.org/) (`r631`) - Hard disk option ROM
- [Multi-Floppy BIOS Extension](https://github.com/skiselev/floppy_bios) (`2.7`, Sergey Kiselev) - Floppy option ROM
- [FatFs](http://elm-chan.org/fsw/ff/) (`R0.16`) - FAT filesystem used by the PicoCalc port
- [SingleStepTests/8088](https://github.com/SingleStepTests/8088) - Hardware-captured 8088 CPU test suite
