# pico/picocalc - the PicoCalc runtime

The runtime for the ClockworkPi PicoCalc: a Raspberry Pi Pico H (RP2040) or
Pico 2 (RP2350) in a handheld with a 320x320 LCD, a keyboard, an SD card slot,
speakers and a battery. It raises the clock to 250MHz and starts a VM whose
configuration is on the SD card, chosen at power on, or with none boots MS-DOS
3.30 from the floppy image in flash. The guest's screen and the status rows
below it are drawn by the second core while the first runs the VM, paced to
real time. It takes the PicoCalc's keyboard as its own and plays the PC
speaker. DOS's date and time questions are answered by watching the screen, as
`pico/bench` does - there is no clock to set them from, and it keeps the boot
the `dos-boot` workload.

Like `pico/bench` it uses only the core's public interface. CI builds it -
see `pico/bench/AGENTS.md`. Measuring follows `pico/bench/AGENTS.md` and the root `AGENTS.md`.

## The hardware

From ClockworkPi's repository, <https://github.com/clockworkpi/PicoCalc>:
the mainboard schematic, the samples under `Code/`, and the ST7365P
datasheet. Pinouts online disagree, and one has the audio pins wrong, so
check a pin against that repository.

| part | connection |
| --- | --- |
| Module | Raspberry Pi Pico H (RP2040: two Cortex-M0+ at 125MHz stock, 264KB SRAM, 2MB flash) or Pico 2 (RP2350: two Cortex-M33 at 150MHz stock, 520KB SRAM, 4MB flash) |
| LCD: ST7365P, 320x320 | SPI1's pins, driven by PIO. SCK 10, MOSI 11, MISO 12, CS 13, DC 14, RST 15 |
| Keyboard and power: an STM32 | I2C1. SDA 6, SCL 7, address `0x1F` |
| SD card | SPI0. MISO 16, CS 17, SCK 18, MOSI 19; card detect 22 |
| PSRAM, 8MB | PIO SPI. CS 20, SCK 21, MOSI 2, MISO 3 |
| Speaker | PWM on GP26 and GP27, filtered and amplified on the mainboard |

## Building and flashing

```sh
PICO_SDK_PATH=/usr/share/pico-sdk ./pico/picocalc/build.sh pico
PICO_SDK_PATH=/usr/share/pico-sdk ./pico/picocalc/build.sh pico2
./pico/bench/run.ts build-pico/picocalc/yax86_picocalc.uf2
```

- **`build.sh` requires `pico` or `pico2` (passed to CMake as
  `-DYAX86_PICO_BOARD`, which also has no default)**: `pico` (`rp2040` / `pico`)
  builds into `build-pico/picocalc`, `pico2` (`rp2350-arm-s` / `pico2`) builds
  into `build-pico2/picocalc`, and anything else is rejected. On `pico2`,
  `PICO_EMBED_XIP_SETUP=1` is set so `crt0` embeds and runs `boot2` rather
  than leaving the RP2350 bootrom's fallback XIP timing in place; the flash
  SPI divider for raised clocks is updated in SRAM in `src/init.c` before
  raising `clk_sys` rather than fixed at build time.

- **Output is logfmt over USB serial** (`core/AGENTS.md`): a `boot_stage`
  line per stage, then `event=done`, said again to a host that attaches
  later. USB CDC drops what is written with no host, so nothing is. The
  status is the answer to the `report` command, which `run.ts` sends at
  `done`, so it reads this image as it does the bench.
- `src/runtime_log.c` holds the loggers: the VM's at `error`, as the
  bench's, the runtime's own modules at `info`, and a third for core 1, since
  a logger builds lines in its own buffer. The SDK's stdio locks around each
  write, so lines come out whole.
- **Each core has a 4KB stack, core 1's directly below core 0's**, so core 0
  running past the bottom of its own writes over the frames core 1 is in,
  which hangs core 1, and with it drawing and screenshots, with nothing said.
  `src/stack_usage.c` paints both at startup, and the report's `stack` group
  gives the most of each ever used. Core 0 peaks at about 2.8KB while a VM
  runs, and about 2.1KB in launcher mode, renaming a VM other VMs name. Two
  things keep it there. What a screen carries out, such as renaming,
  cloning or reading the card, is kept out of line with `__noinline`, so
  that only the one running has its locals on the stack. And a report is
  answered in parts, none inlined into another, since a group's fields take
  stack until the function they are in returns: 1.5KB for all of them.
  `-fstack-usage` gives each function's frame.
- **Flashing replaces ClockworkPi's factory firmware** - a boot loader at
  offset 0, PicoMite at 200KB, and PicoMite's storage at 968KB on a Pico H
  (2MB of flash), or a 4MB image on a Pico 2. Back it up before the first
  flash:
  ```sh
  picotool save -a picocalc-factory-flash.bin              # Pico H (RP2040, 2MB)
  picotool save -a pico2-factory-flash.bin                 # Pico 2 (RP2350, 4MB)
  picotool load -f -x -o 0x10000000 <factory-flash>.bin    # restore either image
  ```
  The factory firmware has no picotool reset interface; opening its serial port
  at 1200 baud reboots it into BOOTSEL: `stty -F /dev/ttyACM0 1200` on
  Linux, `stty -f /dev/cu.usbmodem<location> 1200` on macOS.
- `YAX86_PICOCALC_DRAW_SCREEN=0` builds an otherwise identical image that does
  not draw the guest's screen, into `build-pico/picocalc-no-draw` (or
  `build-pico2/picocalc-no-draw` for `pico2`), which is how drawing's cost
  is measured.
- **The Pico is powered by its USB cable**: a crashed board needs the cable
  replugged, not the PicoCalc's power button. The PicoCalc's own power must be
  on for the keyboard controller and SD card.

## The dos-boot invariant

- **With no VMs on the card, the machine is the bench's with a second
  floppy drive**: the built-in floppy in drive A, B empty and no hard disk.
  It reaches `A>` in 2,395,505 instructions (and 28,683,920 cycles), the
  bench's 2,348,107 and 47,398 for the BIOS and DOS looking at drive B, which
  is what says the two run the same machine. With a card in, measure it with
  a VM whose `fd1` is a copy of `resources/MS-DOS 3.30/DISK01.IMG`, with
  `fd2=""` and no hard disk: it gives the same counts to the instruction.
  A VM's count depends on its images: DOS330, the two MS-DOS 3.30 floppies
  and a hard disk, takes 2,457,640 (and 29,606,415 cycles). On a Pico at
  250MHz, off the floppy in flash, it takes 4.72 seconds of processor time
  without drawing and 4.82 with it - 123% and 121% of a real PC/XT - and
  4.89 off the card; at 125MHz, 9.44 with drawing, 61.5% (processor-time
  figures from before the floppy option ROM was mapped).
- If the count moves and the bench's does not, the runtime has stopped
  running the measured machine. A key pressed during the boot moves it, which
  is why keys queued before the firmware started are dropped. So does a
  floppy that is not `resources`' byte for byte, or a hard disk image - see
  the SD card section. Compare against a baseline with the same VM, or
  none.
- **These counts are the 128KB machine's**, which a VM with `memory_kb=128`
  runs held directly in SRAM, as a Pico also does without the PSRAM or after a
  crash (on a Pico 2 that fallback is 384KB). With the PSRAM, a VM asking
  for more than `kPicoGuestSRAMSize` pages all of its memory (see "Paging
  guest RAM"), the BIOS testing and DOS sizing more memory; the bench's 640KB
  `dos-boot` takes 2,397,746 and 28,674,947 (128KB direct takes 2,348,578 and
  28,169,209), and the runtime with no VMs at
  640KB 2,398,696 and 28,678,032. On a Pico at 250MHz, DOS330 boots as
  follows:

  | memory | layout | instructions | cycles | processor time | vs a real PC/XT |
  | --- | --- | --- | --- | --- | --- |
  | 128KB | direct | 2,457,640 | 29,606,415 | 5.15s | 120.5% |
  | 256KB | paged (128KB frames) | 2,461,482 | 29,633,906 | 6.01s | 103.3% |
  | 384KB | paged (128KB frames) | 2,458,999 | 29,593,003 | 6.12s | 101.4% |
  | 512KB | paged (128KB frames) | 2,462,558 | 29,592,942 | 6.25s | 99.3% |
  | 640KB | paged (128KB frames) | 2,464,190 | 29,606,119 | 6.37s | 97.4% |
  | 640KB (`video_adapter=mda`) | paged (128KB frames) | 2,437,331 | 29,598,146 | 6.23s | 99.6% |

  On a Pico 2 at 250MHz (measured before the floppy option ROM was mapped, not
  re-measured), DOS330 took 3.11s at 128KB direct (2,416,289 / 28,884,456),
  3.32s at 256KB direct (2,440,603 / 29,150,673) and 384KB direct (2,441,987 /
  29,158,902), 3.94s at 512KB paged with 384KB frames (2,442,676 / 29,158,902),
  3.82s at 640KB paged (3.81s no-draw, 2,439,664 / 29,116,649), and 3.74s at
  640KB with `video_adapter=mda` (2,412,600 / 29,114,560). 384KB direct and
  512KB paged ended on the same `29,158,902` cycle boundary because the boot
  watches the screen every `kBootPollCycles` (238,636 cycles, at 48,000-cycle
  batch boundaries): the extra eight 16KB POST block probes fit within the poll
  window before DOS reaches its `"Enter new date"` polling loop, so both
  advance on the same poll ticks while retiring different instruction counts
  before `date_prompt`.

## Running in real time

- **The VM is paced between batches, and nothing else** (via
  `shared/pacing/pacer.h`): after each batch of
  `kPacerPITTicksPerBatch * cycles_per_pit_tick` CPU cycles (48,000 cycles at
  4.77MHz, about 10ms of guest time at every clock ratio), `PaceToRealTime()`
  sleeps until real time catches up with guest time (`g_pacer.guest_cycles`,
  tracked in 4.77MHz-equivalent cycles with an exact remainder so ratio changes
  introduce no rounding drift, and equal to `g_pacer.cycles` at 4.77MHz). The
  batches are the same either way at 4.77MHz, so pacing cannot change what the
  guest sees.
- **Max mode (`speed=max` in `vm.cfg`) adjusts `cycles_per_pit_tick` between
  batches** from power on, on both RP2040 and RP2350, so the CPU runs close to
  flat out while guest time tracks real time. The controller keeps a fractional
  target `target_x100` in quarter-ratio steps (hundredths, `400` = 4.77MHz,
  step `25` = 0.25 ratio = 6.25% of 4.77MHz) clamped to
  `[400, Y_PLATFORM_MAX_CYCLES_PER_PIT_TICK * 100]`, and `PacerRunBatch()`
  alternates adjacent integer ratios (`floor` and `floor + 1`) via a Bresenham
  phase accumulator so the average matches `target_x100`. Stepping up is driven
  by 250ms windows of active CPU throughput (subtracting `idle_skipped_cycles`
  and excluding `HLT`/bulk-`REP` batches with >64 active cycles per retired
  instruction, leaving 0.20 headroom and only when not lagging). Stepping down
  is driven by pacing lag in `PacerStep()` (stepping down by 0.50 as soon as
  lag reaches 15ms and is not shrinking, well before `kPacerMaxLagUs = 100ms`
  drops guest time), so slow stretches of any instruction mix - including
  `REP MOVSW` scrolling and SD I/O - react before dropping time. On the Pico 2
  `workloads/bench.txt` (0.38s dropped at 4.77MHz), 15ms with no cooldown
  drops 0.62s with 0 drops above ratio 4; 25ms with no cooldown dropped 0.83s
  (0 above 4) and adding a 50ms cooldown dropped 1.39s (7 above 4) for only
  0.4% less wall time. On the RP2040 at 250MHz, Max gains only where the board
  already runs faster than real time (`SIEVE` 1.12x, the other six commands
  1.00x) and drops what 4.77MHz drops (31.8s vs 31.3s, 0 above ratio 4). Every
  change is logged as `speed_ratio_changed`. Render cadence (60Hz), boot
  polling (20Hz), boot timeout (30s) and `emulated_us` all follow
  `g_pacer.guest_cycles`, while `cycles` and "vs a real PC/XT" stay in CPU
  cycles relative to 4.77MHz so figures compare across `4.77MHz` and `Max`.
- Due times come from an anchor where the two clocks agreed, moved forward a
  whole emulated second at a time, so nothing overflows or rounds away.
- **A VM that falls behind catches up by at most 100ms**, like the SDL
  runtime: a short stall, such as a scroll, is made up flat out; a longer one
  is dropped and the anchor moved, lost from the guest's clock and counted as
  `dropped_us`. Drops come in steps of just over 100ms, so builds a few
  milliseconds apart can drop a step apart - compare processor time, not
  drops.
- **Speed is processor time** - elapsed less waited, `busy_us` in the boot
  line and each `boot_stage` - since paced, the boot takes as long as a real
  PC/XT. It matches an unpaced build to within 0.1%.
- **Faster on average is not faster throughout**: at 250MHz the boot drops
  0.40 seconds, 0.30 without drawing. Time prompt to `A>` is DOS printing and
  scrolling at 85% of real time, 91% without drawing - emulation, not drawing,
  holds it back. At 125MHz it drops 3.67 seconds.
- **The idle skip is turned on at the prompt**, not from power on, which would
  move the invariant. Without it the prompt runs at about 83% of real time;
  with it the processor is about 19% busy and emulated time tracks real time.
- The status page's Clock line compares the guest's time of day (the BIOS tick count
  at `0040:006C`) with real time since power on: about a quarter second
  behind from POST, and further only by what was dropped.
- **The system clock is chosen at power on from `yax86/yax86.cfg`'s
  `system_clock_mhz` (`250`, `300` or `360`, defaulting to `250`)**, after USB
  is up and with the watchdog armed (`src/init.c`). If the SD card was mounted
  at stock clock to read `yax86.cfg`, `SdcardUpdateClock()` recalculates
  SPI0's divider against the 48MHz USB PLL right after the clock switch.
- **The XIP flash divider is updated in SRAM before raising `clk_sys`**:
  `SetFlashClkdiv()` runs with interrupts disabled (and before core 1 starts)
  to set the smallest even divider keeping flash at or below stock (62.5MHz on
  `pico`: /4 at 250MHz, /6 at 300 and 360MHz; 75MHz on `pico2`: /4 at 250 and
  300MHz, /6 at 360MHz), so 250MHz keeps full flash speed.
- **Core voltage follows the clock**: 1.20V for 250 and 300MHz, and 1.30V
  above 300MHz. Both boards passed `dos-boot` and `workloads/bench.txt` at
  360MHz/1.25V (leaving 50mV margin at 1.30V), and passed two-hour sustained
  `speed=max` soaks on `workloads/bench.txt` at both 300MHz/1.20V and
  360MHz/1.30V inside their closed cases with zero paging, PSRAM or disk errors
  (die temp peaking at 29.5°C / 32.8°C on RP2040 and 37.4°C / 40.3°C on RP2350;
  `workloads/word.txt` also passed on RP2350 at both clocks).
- **A non-default clock (`300` or `360`) runs on a 30-second trial and reverts
  itself on failure**: the watchdog stays armed (6s timeout) through
  `PsramInit()`, peripheral init and the first 30 seconds of running, and
  `InitClockTrialTick()` feeds it only while `watchdog_hw->scratch[4] != 0` so
  `picotool reboot -f` (which clears `scratch[4]` and shortens the countdown
  to 100ms) is never blocked and never mistaken for a failure. A clock-switch
  hang, PSRAM self-test failure or hang, watchdog timeout during the trial, or
  hard fault reverts the next boot to 250MHz, saves `system_clock_mhz=250`
  back to `yax86.cfg` at stock clock before raising, keeps paging enabled,
  logs `clock_reverted`, and posts a status message. Once the 30-second trial
  passes, the watchdog is disarmed (`clock_trial_passed`); deliberately, a
  later hard fault on a non-default clock still reverts to 250MHz rather than
  only disabling paging for one start (as a fault at 250MHz does). At 250MHz
  the watchdog is disarmed as soon as the clock switch is survived (a hang at
  250MHz itself falls back to stock as `skipped_after_hang`).

## The LCD

- The register values are ClockworkPi's, but RGB565 rather than their RGB666 -
  two bytes a pixel rather than three.
- **The serial interface is driven by PIO, not the SPI block.** `src/lcd.pio`
  is two instructions, a bit every two cycles, the clock on a side-set pin.
  The SPI block runs from the peripheral clock, which `set_sys_clock_khz()`
  moves to the 48MHz USB PLL on an overclock - see `set_sys_clock_pll()` in
  the SDK's `clocks.c` - capping the LCD at 24MHz; keeping it on the system
  clock (`PICO_CLOCK_ADJUST_PERI_CLOCK_WITH_SYS_CLOCK`) takes the keyboard's
  I2C and the card's SPI to 250MHz too. PIO runs from the system clock, which
  the overclock raises anyway.
- **The serial clock is 62.5MHz** at 125MHz and 250MHz. The datasheet rates
  writes at about 15MHz and ClockworkPi asks for 25MHz; it draws cleanly at
  62.5MHz, and at 125MHz that took drawing from 7.4% of `dos-boot` to 5.2%.
- **The control lines are held 50ns around every transfer**, covering the
  datasheet's write timings, the tightest CS high for 40ns. At 250MHz without
  it, grey text came out green through PIO - bytes swapped - and the SPI
  block drew nothing, which looked like the SPI block or the rate failing and
  was neither: with the hold, the SPI block draws at every rate tried from
  31.25 to 62.5MHz.
- **`LcdWaitIdle()` waits for the FIFO to empty before clearing the stall
  flag**: the state machine was stalled before the last byte was queued, so a
  flag cleared earlier can be set by the old stall and end the wait early.
- A write is `LcdBeginWrite()`, any number of `LcdWritePixels()`, then
  `LcdEndWrite()`: window commands, DC and CS once per window, since the core
  hands pixels over 32 at a time. Raising CS does not end a memory write -
  the next command does.

## The guest's screen, and what drawing it costs

- **Text renders 320x250 in the 4x10 font**, handed to the core through
  `YPlatformConfig.video_text_font`, in the top 250 rows, for both the CGA and
  the MDA; the status rows take the bottom 20. The core renders only what
  changed, as rectangles, and the panel keeps its own frame memory, so each
  region goes straight to it: `begin_render_region` opens a window and
  `write_pixels` streams RGB565. The MDA has no graphics modes, and its 4KB of
  video memory sits at the start of the 16KB `g_vram`.
- **The CGA's graphics modes render 640x200 and are drawn at 320x250**, in
  the same area: two pixels across to one, four rows down to five, every
  fourth row twice. That fills the area, and 320x250's 1.28 is close to a
  4:3 monitor's 1.33. The core's graphics dirty rows are four scan lines, so
  a region always maps to whole panel rows. The 320x200 modes double every
  pixel, so halving loses nothing; in 640x200 a pair is drawn as the color
  between them, keeping a one-pixel line at half brightness. A graphics row is
  assembled in a buffer, since a doubled row is sent twice; text goes
  straight through.
- **Core 1 draws everything on the LCD, and core 0 never touches it**
  (`src/display.c`). Core 0 hands over a copy of the guest's screen from
  `YVideoCopyForRender()`, the status values as text, and requests to turn
  the panel off and on or read it back, one word through the inter-core FIFO
  each.
- **Each buffer handed over has a flag only core 0 sets and only core 1
  clears**: set once filled, cleared once drawn, and left alone by core 0
  while set, so neither core waits. Drawing figures both write are under a
  lock.
- A frame is sent once per emulated frame, 60 a second, between batches,
  with `DisplaySendFrame()`, which never waits. One sent while core 1 is
  still drawing is not copied and counts as late; what changed goes with
  the next. Four are late during `dos-boot`.
- **Drawing costs core 0 1.5% of `dos-boot`** at 250MHz: 4.7975 seconds
  against 4.7267 without, the same instructions, a spread under 0.01%. On
  core 0 it cost 5.3%. Of the 0.071 seconds, 0.010 is copying 16KB of video
  memory 70 times; 0.037 is core 1 drawing at the same time, sharing the XIP
  cache and SRAM with code that runs from flash (a build that skips drawing
  with the code linked measured 4.7607); and 0.024 is flash layout.
- Core 1 spends 0.271 seconds in `YVideoRender()` over 70 frames and 366,320
  pixels, against 0.245 when core 0 drew alone. **That moves with flash
  layout**: blanking code that runs only after the boot once took drawing at
  125MHz from 5.2% to 4.8%. Compare against a baseline built from the same
  code.
- **What is left is processor time, not the bus**: the pixels take 0.094
  seconds on the wire at 62.5MHz, and the rest - about 115 cycles a pixel -
  is the text renderer, a callback per 32 pixels and the RGB565 conversion,
  all running from flash.
- A scrolling screen redraws all 80,000 pixels a line, about 53ms at 250MHz;
  the VM runs on, and the frames due are drawn together. Putting drawing
  code in SRAM has not been tried. Nor has timing a full graphics frame.
- **The display turns off after `display_timeout` seconds with no key** (120
  without a setting): in launcher mode while neither counting down nor
  exporting over USB (including a list waiting under `boot_delay=never`), and
  in emulator mode once the boot is over or the menu is open.
  `src/display_power.c` puts the panel's display off and into sleep,
  `LcdSetDisplayOn(false)` - a static image can mark the panel, though `0`
  (`Never`) lets the user opt out and keep it on - and on keyboard controller
  firmware v1.6 and later writes 0 to both backlight registers, turning the
  keyboard LEDs off and dimming the display backlight to whatever floor the
  controller allows (16 of 255 on ClockworkPi's stock v1.6/v1.7, 0 on
  third-party controller firmware), logged as `module=display` `timeout`.
  Nothing is rendered while off; changes wait in the live state. A key wakes
  the panel and restores `display_brightness` and `keyboard_brightness`
  (`module=display` `resume`) - the panel keeps its frame memory, so only
  changes are drawn. A waking press (with its repeats and release) or repeat is
  swallowed so waking never acts on a screen nobody could see or types blind
  into the guest, while a waking release is passed on so a key held across the
  timeout still comes up in the guest.

## The keyboard controller

- **It answers a register at a time**: write the register number, read two
  bytes. ClockworkPi's 16ms wait between is not needed - the answer is ready
  as the number arrives - except for the version read at startup. **Write a
  register number before every read**: firmware before April 2025
  (`f58e85e`) freezes SCL otherwise, which is exactly what a bus scan does.
- **The bus runs at 10kHz**, as in ClockworkPi's samples. Every read
  succeeded at 10, 100 and 400kHz alike; a 10kHz read, about 5ms, finishes
  well within the batch that collects it.
- **The key FIFO is read without waiting, once a batch, on core 0**:
  `SouthbridgePollKey()` queues a whole read in the I2C block's FIFO, and the
  next call collects it and queues another - about 3.5us a batch, 2.1ms over
  `dos-boot`. An unacknowledged read aborts and is counted; one that never
  completes resets the block after 50ms. A read a batch is about a hundred a
  second against a 31-key FIFO, so typing never comes near it.
- **The controller queues keys whatever reads them, and runs on while the
  Pico restarts**, so its FIFO can be full of old keys - the first boot with
  the poll typed 31 of them and moved the invariant. Everything until the
  first read that finds it empty is dropped.
- **The poll's cost to `dos-boot` is layout**: 0.42% slower than master, of
  which a build whose poll returns at once accounted for 18ms of 20.
- **The version register answers from v1.6** (`410f8fc`, March 2026); earlier
  firmware answers unknown registers with zeros, reported as "older than
  v1.6". **v1.7 reports itself as v1.6**: its one change did not touch
  `BIOSVERSION`. The battery register answers
  `[0B, percent]`. The display and keyboard backlight registers, `0x05` and
  `0x0A`, answer `[reg, brightness]` and are written with
  `[reg | 0x80, brightness]`, then read back to learn what the controller
  applied. ClockworkPi's stock v1.6/v1.7 passes writes to `0x05` through
  `lcd_backlight_update(0)`, which rounds to steps of 16 and clamps to 16..240
  even over I2C - so writing 0 dims the display backlight to 16 rather than 0,
  while `0x0A` (`kbd_backlight_update(0)`, steps of 32) goes all the way to 0;
  third-party controller firmware allows 0 on `0x05` as well. Firmware before
  v1.6 mishandles I2C writes to `0x05`, so both registers are touched only
  from v1.6 on. While the display is on, the key FIFO poll reads them after
  `Alt` comes up and every five seconds so shortcut changes can be saved to
  `yax86.cfg`.
- **It can stop acknowledging for minutes**: the development unit, then
  older than v1.6, acknowledged nothing for two boots, then everything, cause
  unknown. v1.6 restarts its I2C after 2.5 quiet seconds, so the boot-time
  read retries for three; the key poll just tries again each batch.
- **Flashing it** is ClockworkPi's procedure from their wiki: DIP switch 1
  on the back, power on, and `stm32flash` through the USB-C port's CH340
  (`1a86:7523`). Read the old firmware back first - `stm32flash -r old.bin -S
  0x08000000:131072 /dev/ttyUSB0` - and the new one after, since `-v` does not
  check the whole image. The development unit came with v1.4 (byte for byte
  `Bin/PicoCalc_BIOS_v1.4.bin`) and runs v1.7; a second PicoCalc came with
  v1.2 (`Bin/PicoCalc_BIOS_v1.2.bin`), which acknowledged nothing at all for
  long stretches. Flash a new unit's controller to v1.7 before using it as a
  test board.
- **After flashing it may not power on until it loses power completely** -
  both cables and the batteries out. A long press shuts the device down, so
  it is no way to try.

## The keyboard

- The controller reports characters, not keys: ASCII, with codes above 0x80
  for keys ASCII lacks, each pressed, held or released. `src/keymap.c` turns
  them into set 1 scancodes.
- **Shifted characters arrive shifted** - `!`, not Shift and 1 - and Shift,
  Ctrl and Alt also arrive as keys. So a character is sent as the PC key that
  types it, both cases alike, and modifiers as they come: the guest sees
  Shift held and the 1 key and makes the `!` itself.
- **PC keys the PicoCalc lacks arrive as shifted forms of others**: F6-F10 on
  F1-F5, Home on Tab, End on Delete, Page Up and Down on Up and Down, Insert
  on Enter (and Alt+I), Break on Esc. On a PC/XT these are keypad or
  separate keys that Shift would change - Shift and keypad Page Up is a 9 - so
  each goes as a whole press and release, with any Shift and Alt the guest
  thinks are held let go around it, and its release sends nothing. Ctrl is
  left alone, so Ctrl+Shift+Esc is Ctrl-Break.
- A held key repeats as make codes, from 300ms, ten a second.
- **Releases need not match presses**: the controller works the character
  out again on release, with the modifiers held then, so Shift let go before
  the 1 releases `1` - the same PC key, so correct. For the shifted forms it
  is not, the other reason their releases send nothing. The leftover case -
  arrow, Shift, arrow released - reports Page Up released, so the arrow is
  never broken; a PC/XT BIOS ignores a keypad key's release.
- Alt with comma, full stop, space and B belong to the controller (backlights,
  battery) and are never reported; Shift with Left or Right reports nothing.

## VMs

- **The card's data is three models**, each a struct and the functions
  that act on one through a pointer, with the caller owning the instance:
  `src/settings.c`, the card's settings; `shared/vm/vm_config.c`, one VM's
  `vm.cfg`; and `shared/vm/vm_list.c` / `shared/vm/vm_ops.c`, the list of VMs
  and what changes them as folders, which are create, edit configuration,
  rename, clone and delete.
  Rename and delete keep `boot_default` naming a VM that is there.
- **A VM is a folder in `yax86/vm`**, `shared/vm/vm_config.c`, holding `vm.cfg`,
  which names its drives' images, its video adapter and its memory size, and
  the images that are its own. Every folder there with a `vm.cfg` is one, named
  for the folder, and there are no VMs anywhere else. Config files
  (`yax86.cfg` and `vm.cfg`, parsed and updated by one tokenizer in
  `shared/config/config_file.c`) accept any number of `key=value` pairs per
  line, treat tabs as spaces, strip a leading UTF-8 BOM, match keys
  case-insensitively, allow spaces/tabs around `=` (`key = value`), and treat
  `#` as a comment after leading whitespace or after a value (keeping `#`
  inside quoted values and unquoted words). A path is relative to the file's
  folder - `..` followed - or to the card's root with a leading `/`, so VMs
  can share images and keep their own:

  ```
  # yax86/vm/dos330/vm.cfg
  fd1=../../images/msdos330/disk01.img
  fd1_type=360k
  fd2=../../images/msdos330/disk02.img
  fd2_type=360k
  hd1=hd1.img
  video_adapter=cga
  memory_kb=640
  speed=1x
  ```

  `fd1` and `fd2` are 360KB, 720KB, 1.2MB or 1.44MB floppies, their format
  taken from the image's size and checked against `fd1_type` and `fd2_type`
  (`360k`, `720k`, `1.2m` or `1.44m`, `360k` without it, so an existing VM with
  a 720KB image and no `fdN_type` fails to open with `"wrong disk type for
  drive"` until `Drive type` is set to `720KB`), `hd1` and `hd2` the hard disk
  controller's master and slave (any whole number of 512-byte sectors larger
  than 1.44MB up to 504MB, with geometry from `YHDCGeometryFromImage()`),
  `video_adapter` is
  `cga` or `mda`, `cga` without it, `memory_kb` is a multiple of 16 from 64
  to 640, 640 without it, and `speed` is `1x` or `max`, `1x` without it. 16KB
  is the granularity GLaBIOS probes conventional memory at; MS-DOS 3.30 stops
  with `Configuration too large for memory` at 64KB, so 128KB is the smallest
  size it boots in. Without a VM, the built-in 360KB floppy runs with the CGA,
  640KB and `1x`. A key `vm.cfg` has that this
  firmware does not know is logged as `vm_config_key_ignored` on each read,
  with the file's path and the key, and skipped, so a file written by a later
  firmware still reads and a Configure save keeps the line; an unrecognized
  `video_adapter` or `speed` name is logged as `vm_config_value_ignored`, runs
  with its default, and a Configure save keeps the original line until that
  setting is explicitly changed. Malformed lines and invalid strict settings (drive paths,
  `fdN_type`, and `memory_kb`) are logged as `vm_config_problem` with the first
  problem kept, while later valid lines are still read so VM copy, rename, and
  delete still see every drive. Loading a VM logs `vm_loaded` with its `path`,
  `video_adapter`, `memory_kb` and `speed`.
- **A drive can be left out of the machine**, by leaving it out of
  `vm.cfg`. Floppy disk 1 is always there, `fd1=""` or not named holding no
  disk. Floppy disk 2 not named is not there: the BIOS's switches report one
  floppy drive - POST shows `FDD [ 1 ]` - and DOS's B: is drive A by another
  name, asking for B:'s disk in it, as on a one-drive XT; `fd2=""` is a
  second drive with no disk. A hard disk with no image, not named or `""`,
  is not there either: the XTIDE BIOS finds no drive, and nothing can be put
  in one while the VM runs. A drive not there is "disabled" on the form and
  the VM's page, and left off the status rows and the in-VM menu.
- **The drives are floppy disks 1 and 2 and hard disks 1 and 2, FD1, FD2,
  HD1 and HD2, not A to D** - in `vm.cfg`, the menu, the status rows and
  the report. DOS gives letters to
  partitions: each disk's primary partition, first disk then second, then
  each one's logical drives. So a second partition on hard disk 1 comes after
  hard disk 2's first, and with hard disk 1 blank, hard disk 2's partition is
  C:. 1 and 2 are FDISK's own numbers for them. The floppies follow the same
  pattern, though DOS calls them A: and B:.
- **`yax86/yax86.cfg` holds the card's settings**: `boot_default`, the name
  of the VM to highlight and start - `boot_default=DOS330` - `boot_delay`,
  the seconds the list waits for a key (0 to 60, 5 without it, 0 to start the
  default without showing the list, or `never` to show the list and wait for a
  key, set from Settings), `font`, the 4x10 font (`ymini`, `atari800`,
  `miniwi` or `creep`, `ymini` without it), `display_timeout`, the seconds
  with no key before the display turns off (0 to 3600, 120 without it, 0 to
  stay on), and `display_brightness` (1 to 255, 255 without it) and
  `keyboard_brightness` (0 to 255, 0 without it), applied on controller
  firmware v1.6 and later and updated as the `Alt` shortcuts change them, and
  `system_clock_mhz` (`250`, `300` or `360`, `250` without it), applied at
  power on before peripherals start. Each key read is logged as
  `settings_key`, with its value. A key it does not know is logged as
  `settings_key_ignored` and skipped, and an unknown `font` or
  `system_clock_mhz` value is logged as `settings_value_ignored` and keeps its
  default, so a file written by another board or a later firmware still reads.
  Any malformed line or out-of-range value is logged as `settings_problem`
  (only the first problem is shown), while the rest of the file is still read
  and applied.
- **At power on, with a card, the menu lists its VMs**, before the VM
  exists, then a separator line, Manage VMs - see below - USB mass storage -
  see "The USB device" - and Settings (which holds System clock, Font, Display
  timeout and Boot delay). The countdown runs on the list's bottom edge until a
  key is pressed, then the default starts; Boot delay's `Start at once` (0)
  skips the list from the next power on, with Power off in a VM's menu bringing
  it back, and `Never` shows the list with no countdown, as after Power off.
  With no VMs the list has Manage VMs, USB mass storage and Settings, with no
  separator, and nothing counts down or starts by itself; the built-in floppy boots only without a
  card. Every page reached from the list is drawn the list's
  size, as there is no guest's screen yet to draw under a smaller box. A file that does not read keeps
  the list up with its problem on the keys row - `BROKEN: line 2: memory_kb is
  not 64 to 640 in steps of 16` - as do bad settings, which still apply the
  rest of `yax86.cfg` (including `boot_default`) and start the countdown with
  the first problem shown. A `boot_default` naming no VM is one, and the
  first VM listed is the default instead, so a mistyped name still
  boots. Unless `boot_delay` is `never`, the countdown is what lets a board
  left alone, or a host measuring the boot, still boot. `shared/ui/launcher_menu_screen.c` is
  the launcher menu, a screen like any other, and only chooses: it counts
  down, and opens the screen of each row itself, but a VM chosen, or the
  card given to the host by USB mass storage, closes it with why, in a
  `LauncherMenuExit`. `src/launcher.c` is launcher mode, `LauncherRun()`,
  and does everything with the card: it reads the VMs, the settings and
  the start note, loads a VM to start at once or shows the launcher menu,
  and runs the loop until a VM is loaded. Once the menu closes it loads the
  VM selected, or reads the card again, and shows the menu again if no VM
  loaded. The loop answers debug commands, its own and the common ones.
  Through `shared/ui/screen.h` (`ScreenStack`), it translates key events with
  `KeymapToUIKey()`, clears any status-bar problem on a key press before
  dispatching, and hands the screen showing its keys, a tick for
  what happens with time, and a box to draw in. It composes the status
  rows itself, with `src/launcher_status_bar.c`, from the keys
  `ScreenStackHint()` gives: the router leaves the rows to each loop, as the
  VM's have its drives and locks too. A `Screen` is those functions, `on_key`,
  `on_tick` and `on_draw`, with `on_resume` for showing again and its page's
  name for the report. The router keeps the screens as a stack, the list at the
  bottom, and only the one on top is called, so the stack's depth adds
  nothing to core 0's. Calls go one way, from the loop to the screen and
  from the screen down.
- **A screen draws into the box the loop hands it, and the loop sends it**:
  the loop takes a box from `DisplayBeginBox()`,
  `ScreenStackDraw(&g_screen_stack, box)` says whether the screen drew into it,
  and the loop then sends it to core 1 with `DisplayEndBox()`. A screen draws only when its dirty flag, the
  `bool` its `Screen.is_dirty` points at, is set. The router sets it when the
  screen opens and when it shows again, and clears it once `on_draw` has
  drawn, so `on_draw` only draws, and an `on_resume` with nothing to do is
  left out. The sending is each mode's, as the status rows
  are, so that a mode can do what it needs first. Launcher mode has nothing
  to do: every box it draws is the size of a list at least, and covers the
  last.
- **A screen whose figures change with time reads the clock itself**, in
  its `on_tick`, and sets its dirty flag when they are due: USB mass
  storage while it shares, and the in-VM menu's Status page (via its `now_us`
  callback in `shared/ui/status_screen.h`), each every
  second. Both modes' loops call `ScreenStackTick()` on every pass while a
  screen shows. The loop passes no time, since most screens change only on
  a key.
- **Every page is a screen of its own**, and is opened through its own
  open function, which takes what the page works on as parameters:
  `SettingsScreenOpen(&g_settings)`. The parent holds the state and passes
  pointers down; a child writes what it chose through them, and when it
  returns `ScreenBack()` the parent's `on_resume` finds it there. A result
  carries no value, only what the router does: stay, open a screen, back,
  or close every screen, so `shared/ui/screen.h` knows nothing of VMs and serves any
  menu. The list writes the VM chosen through the pointer
  `LauncherMenuScreenOpen()` took, `main.c`'s `g_vm`, and closes; the loop ends when no
  screen is open. Back from the bottom screen closes too. The open
  function is typed, so a page cannot be opened without its state, and
  there is no `void*` context. Each screen is on the stack at most once, so
  it keeps those pointers and its own state, such as the item selected, in
  statics. `main.c` holds the models, `g_vms`, `g_settings` and `g_vm`,
  and passes them to `LauncherRun()`, which passes them down; nothing
  asks the launcher for them back. Settings, System clock, Font, Display timeout
  and Boot delay are screens, in `src/settings_screen.c`,
  `src/system_clock_screen.c`, `src/font_screen.c`,
  `shared/ui/display_timeout_screen.c` and `shared/ui/boot_delay_screen.c`, and so are USB
  mass storage, the page while it exports, and the question before an unsafe
  disconnect, in `src/usb_storage*_screen.c`; and Manage VMs and every page
  under it, in `shared/ui/vm_manager_screen.c` and
  `shared/ui/vm_*screen*.c`; and the list
  itself, in `shared/ui/launcher_menu_screen.c`.
- **An `on_resume` returns a result, as a key does**, so a parent can act on
  what its child left: the USB page, finding exporting ended, goes back too,
  and the list, told through `g_did_export`, reads the card again.
- **The browser is a screen any parent opens**: `BrowserScreenOpen()` takes
  the images to list, the folder, the image already chosen, and where to
  write the one chosen. A parent that cannot use the image, such as one
  that does not open for USB, shows why and returns
  `BrowserScreenReopen()`, which puts the browser back as it was left.
- **The firmware runs in two modes, one after the other**: `main()` has
  `src/init.c` initialize the system, then runs `LauncherRun()`, which
  returns once a VM is chosen, and `EmulatorRun()`, which runs it for as
  long as the board has power. Nothing goes back from the emulator to the
  launcher but a reboot, with the start note. `main.c` holds what both
  share and passes it down: the `InitStatus` initializing the system
  found, for the report and the status page; guest RAM, which the launcher
  borrows for copies until the VM starts; the card's VMs and settings; and
  the VM chosen. `InitSystem()` is out of line, so that its locals are off
  core 0's stack while the modes run.
- **The report gives the list as the menu**, `open=true` with its page, and
  pacing counts the time before a VM starts as paused, as it does the menu.
- **A VM's image that does not open leaves its drive empty**, and the
  message row says why after the start; so does one named for two drives,
  which goes in the first. There is no falling back to the built-in floppy
  once a VM names its drives.
- **Without VMs - no card, or none in `yax86/vm` - drive A holds the
  read-only floppy in flash** and no other drive has a disk, so a PicoCalc
  with no card still boots; without a card, at once, with no list. No image on the card is looked for by name:
  every image a VM uses is one its `vm.cfg` names.
- **`shared/config/config_file.c` reads and updates every configuration file**
  (with `shared/settings/settings.c` parsing and saving `yax86/yax86.cfg`,
  wrapped by `src/settings.c` for PicoCalc's font table, `system_clock_mhz`,
  and card mounting): `ConfigFileRead()` hands each pair to the caller, and
  `ConfigFileUpdate()` sets keys to new values. An update changes only
  those pairs, where they stand: comments, other pairs and line ends stay,
  a key with no pair gains a line at the end, and a missing file is
  created. Values are written with the core's `YLogfmtLine`, so they are
  quoted exactly as `YLogfmtParse()` reads them back. The new file is
  written in full beside the old with the extension `.new` -
  `yax86/yax86.new` - before the old one is removed and it is renamed, so
  a write cut short leaves the old file.
- **The VM started becomes `boot_default`**, so the next power on
  highlights it and starts it after the countdown. `yax86.cfg` is written
  only when the default changes - a board that starts its default every
  time never writes. A failure says why on the message row and the VM
  starts anyway.
- **A floppy swapped or ejected in the menu is saved to the VM's
  `vm.cfg`**, so the next start has the same disks: `fd2=""` once
  ejected, and an insert that fails leaves the drive empty and saves it
  so. Without a VM there is no file, and nothing is saved.
- **Paths are written as a person would**, by `FSRelativePath()`:
  relative to the file's folder, climbing out with `..`, when the two
  share a folder from the root - `../../images/msdos330/disk02.img` from
  a VM in `yax86/vm` - and from the root with a leading `/` when they
  share none, preserving the original filename case.

## Managing VMs

- **Manage VMs, from the list, makes, edits, renames, clones and deletes
  VMs**, through `shared/vm/vm_ops.c`: a page listing the VMs and then New VM
  (after a separator line if there are any VMs), a page for each VM with its
  memory size and video adapter on one line (`Memory: 640K (paged)  Video:
  CGA`) and then the images in its drives - two drives a line, A and B then
  HD1 and HD2 - over Configure, Rename, Clone and Delete, a name typed for
  Rename and Clone, and a question before Delete. Afterwards it shows the list
  of VMs to manage again with the VM renamed or made chosen - after Configure,
  the VM's page - and the list at power on waits for a key, as after USB mass
  storage.
- **The VM manager's screen holds a `VMManager`, in `shared/ui/vm_manager.c`, and
  passes it down**: the launcher's VM list and callbacks, the copy buffer, and what a
  screen changed. Each change is carried out by the screen that confirms
  it: the name screen renames and clones, the question deletes, the form
  creates and saves. A name or drives that will not do leave that screen
  up with the problem, to try again; a change made, or failed part way,
  is noted in the state and the screen goes back. The pages between pass
  the Back on, and Manage VMs reads the list again and chooses the VM the
  note names, opening its page again after an edit.
- **A copy's page is drawn from the copy's progress callback** by
  `VMManagerBeginCopy()`, not as a screen: the loop that would draw a screen
  waits for the copy, and nothing can be pressed until it is done.
- **A box holds at most `kDisplayBoxMaxRows`, 12, rows**, and
  `ListBoxDrawItems()` leaves out text lines past what fits rather than
  drawing past the box's rows. A VM's page with a line per drive over four items needed 13.
- **A VM's folder is its own, and an image outside it shared.** Rename
  moves the folder with `f_rename()`, at once whatever is in it; Clone
  copies all of it, at any depth; Delete removes all of it, its `vm.cfg`
  last, so that a delete cut short still lists a VM to delete again. An
  image a VM names outside its folder is neither copied nor deleted, and a
  clone names the same one. `vm.cfg` needs no change for either: its paths
  are relative to its own folder, which a sibling has at the same depth.
- **What names a renamed VM or a file in its folder follows it**:
  `boot_default`, and the drives of every VM listed, the moved VM's own
  included, which are written again by `VMConfigSaveDrive()` - so a path
  written from the root comes back relative. A clone's drives naming a file in the
  original's folder are written to name its own copy. Delete leaves other
  VMs' drives naming a file in the folder as they are, to find it gone when
  they start, and its question names those VMs; `boot_default` naming the
  VM is cleared, making the first VM listed the default.
- **A name is up to 8 letters, digits, `-` and `_`**, in capitals: a
  compact VM folder name with no extension (`kFSMaxFolderName`), kept
  8.3-safe even though FatFs reads long filenames for disk images and
  folders. The names of DOS's devices, `CON` and `LPT1` and the rest, are
  refused, since DOS cannot open a folder named so. A name that will not
  do says why on the keys row and leaves it to be typed again; a rename
  to the same name, in any capitals, does nothing.
- **New VM is a form**: the name, typed in place while its row is chosen,
- **New VM is a form**: the name, typed in place while its row is chosen,
  Memory - `128K`, `256K`, `384K`, `512K` or `640K`, with `(paged)` on sizes
  above `kPicoGuestSRAMSize`, on `src/vm_memory_screen.c` - Video adapter -
  `CGA` or `MDA`, on `src/vm_video_adapter_screen.c` - Speed - `4.77MHz` or
  `Max`, on `shared/ui/vm_speed_screen.c` - floppy disks 1 and 2,
  hard disks 1 and 2, and Create. Each floppy drive's page
  (`src/vm_drive_config_screen.c`) has Drive type (`360KB`, `720KB`, `1.2MB` or
  `1.44MB`, on `src/vm_floppy_type_screen.c`), then the disk in the drive:
  Empty, the blank-image sizes that drive type accepts (`New floppy image
  (360KB)`, `(720KB)`, `(1.2MB)` or `(1.44MB)`), and Existing floppy image, an
  image from the browser that fits the drive type. Floppy disk 2 is left out
  with the drive type Disabled, first on its list, which goes straight back to
  the form, and its page then has only Drive type: being there is the drive's
  setting, not a disk to put in it, so it is not among the disks. A hard disk
  is Disabled, New disk image (opening `shared/ui/vm_hard_disk_size_screen.c`
  to type a target size in whole megabytes from 2 to 504, prefilled with `20`,
  rounded to whole cylinders), or Existing disk image (any hard disk image
  larger than 1.44MB up to 504MB). A new VM starts with `640K`, `CGA`, floppy
  disk 1 empty (`360KB`), floppy disk 2 and hard disk 2 disabled, and a new
  20MB disk image as hard disk 1. An existing image is
  shared, like any image outside the VM's folder. A floppy drive with no disk
  is "empty" wherever the menu says what a drive holds, as the status rows have
  it. Backspace on the form only ever erases the name - Esc leaves it - so that
  a press meant for the name does not throw the form away. One image in two
  drives is refused before anything is written. Create writes `vm.cfg` with the
  drives there, as paths relative to it, `fd1_type` and `fd2_type` for each
  present floppy drive, and `video_adapter` and `memory_kb` from a `VMMachine`
  in one `ConfigFileUpdate()` through `VMConfigSave()`, which removes the line
  of a drive left out and a line left with nothing else on it.
- **Configure is the same form on an existing VM**, `src/vm_config_screen.c`
  for both, starting from its memory size, video adapter and drives as its
  `vm.cfg` has them, with no name and Save for Create; a hand-edited valid
  `memory_kb` shows on the form (with `(paged)` when above
  `kPicoGuestSRAMSize`) and is kept unless another is chosen. Save writes the
  four drives, the floppy drive types, `video_adapter` and `memory_kb` the same
  way, which keeps the file's comments and other lines. An image of the VM's
  own a drive stops holding stays in its folder - nothing is deleted behind the
  user's back - and goes with the VM.
- **Blank disks live in the VM's folder, unformatted as a new disk was**:
  `fd1.img` or `fd2.img` (360KB, 720KB, 1.2MB or 1.44MB, written as zeros for
  DOS's `FORMAT` — which the floppy controller's Format Track and the
  Multi-Floppy BIOS option ROM make possible, see `core/AGENTS.md`) and
  `hd1.img` or `hd2.img` (2 to 504MB rounded to whole cylinders, for FDISK and
  then `FORMAT C: /S`). A name already in the folder - an edit's new disk
  beside the old - gives `hd1_2.img` to `hd1_9.img` and the like instead, so
  nothing is written over. Before creating blank disks, free space is checked
  with `f_getfree()` and refused if the card does not have room. A blank hard
  disk is allocated contiguously with FatFs's `f_expand()` (which also keeps it
  in one fragment for the fast-seek map) and only its first cylinder is zeroed
  - enough for FDISK and FORMAT, which write their own partition tables, boot
  sectors, FATs and root directories. On a 250MHz PicoCalc a new 20MB hard disk
  takes 0.2 seconds (198ms on Pico, 191ms on Pico 2) and a 504MB hard disk
  takes 1.0 second (1,034ms on Pico, 1,035ms on Pico 2). The rest of the file
  keeps whatever data was previously on those clusters of the card; DOS never
  reads it, but those unwritten sectors go out with the image if it is exported
  over USB. If `f_expand()` finds no contiguous run on a fragmented card,
  creation falls back to writing zeros the whole way (at about 2MB a second,
  about 5.1 seconds for 10MB). Floppies are always written as zeros: a 360KB
  floppy takes a fifth of a second, a 720KB floppy half a second, a 1.2MB
  floppy 0.7 seconds, and a 1.44MB floppy 0.8 seconds.
- **A clone copies through 32KB of the guest's RAM**, which is not the
  guest's until a VM starts, and is zeroed after. Whole runs of the card's
  blocks go straight between it and the card - see "A transfer is 8KB" -
  and DOS330's 10MB hard disk copies in 11.2 seconds, about 930KB a second.
  Blank disks are written from the same 32KB, zeroed first. The
  progress is drawn as it goes, and nothing else runs: keys and commands
  wait for it to finish, and a host's command sent meanwhile can time out.

## The SD card, the floppy drives and the hard disk

- **Images are on the card's FAT volume**, and guest writes go to the card.
  The card is mounted once, at power on.
- **Floppy disk 2 is there only if `vm.cfg` names it**, and without a VM.
  With two drives DOS has a B: of its own rather than one it shares with A,
  prompting for a disk swap; DOS330 names `fd2=""` for that, and its boot
  is measured with two. `YPlatformConfig.num_floppy_drives` sets what the
  BIOS's DIP switches report.
- **The menu changes the disk in either drive** for any floppy image on the
  card that fits the drive's type, or ejects it. `DiskImageClose()` writes back
  the sector held and closes the file; the FDC then reports the drive not
  ready, which DOS shows as "General Failure ... Abort, Retry, Fail?". The
  built-in floppy is not offered again once ejected - a reset brings it back.
- **An image goes in one drive at a time.** Each drive keeps its own copy of
  a sector, so two drives writing one file would each overwrite the other's
  changes; inserting an image the other drive holds is refused with a
  message.
- **`src/fs.c` is the file system beyond a file's bytes**: paths -
  FatFs's, with no leading slash, compared ignoring case as FAT does, and
  resolved or written relative to a folder - the names the runtime gives
  what it makes, listing a folder, and whole folders: their size, a copy
  and a delete, walking down to four folders deep with one pair of paths
  added to and put back, so a level costs the stack only its lengths.
- `shared/fs/file_list.c` lists a folder for the menu's browser: `..`, folders,
  then files matching the accepted image sizes, sorted by kind, then the first
  `kFileListSortKeyLength` (64) characters of each name ignoring ASCII case,
  then `dir_index`, with hidden, system, and unopenable (`"?"`) entries left
  out. It keeps a window of `kFileListWindowSize` (12) compact entries matching
  one screen of the browser (middle-shortened with `'~'` to
  `kFileListDisplayNameLength = 34` characters via `FSShortenName()`, plus each
  entry's 64-character `sort_key` and `dir_index`), so every scan runs in a
  single directory pass with no rereads on prefix collisions. Selecting an entry
  resolves its full 255-character name by `dir_index` (verifying kind, size, and
  shortened name so stale windows refresh instead of opening a different file).
  Rescans have no fixed entry cap (selection indices are `uint16_t`).
- **A floppy image is 360KB (368,640 bytes), 720KB (737,280 bytes), 1.2MB
  (1,228,800 bytes) or 1.44MB (1,474,560 bytes)**, chosen from the file's size
  by `YFDCFindFormat()` and checked against the drive's type with
  `YFDCDoesDriveTypeSupportFormat()`. On a computer, a blank image is
  `dd if=/dev/zero of=fd1.img bs=512 count=<sectors>` (`720` for 360KB, `1440`
  for 720KB, `2400` for 1.2MB, `2880` for 1.44MB), formatted with
  `mformat -i fd1.img -f <size> ::` (`360`, `720`, `1200` or `1440`). See
  `core/AGENTS.md` for how MS-DOS 3.30 reads, boots and formats each.
- **A hard disk image is any whole number of 512-byte sectors larger than
  `Y_FDC_MAX_IMAGE_SIZE` (1.44MB) up to `1024 x 16 x 63` sectors (528,482,304
  bytes, 504MB)**, with geometry chosen by `YHDCGeometryFromImage()`
  from a self-consistent MBR partition table in sector 0 or computed from the
  image's byte length (17 sectors per track and 4 to 16 heads up to 278,528
  sectors, then 63 sectors per track above that). A 10MB image (10,653,696
  bytes) gets 306 cylinders, 4 heads, 17 sectors under both rules. A blank
  image is `dd if=/dev/zero of=hd1.img bs=512 count=<sectors>`, partitioned
  with FDISK and formatted with `FORMAT C: /S` from the boot floppy; New VM and
  Configure make a blank hard disk of any size from 2 to 504MB (default 20MB)
  on the device. Its primary partition starts
  at one track in (sector `sectors_per_track`), so mtools reach a 17-sector
  image as `hd1.img@@8704` (`17 * 512`) and a 63-sector image as
  `hd1.img@@32256` (`63 * 512`).
- `src/sdcard.c` runs the card in SPI mode on SPI0, from the SD simplified
  physical layer spec: 400kHz to bring it up, then 24MHz - the 48MHz
  peripheral clock divided evenly, under the 25MHz default speed limit. Each
  command starts from a fresh select that waits for ready. A block alone is
  CMD17 or CMD24, and a run of them one CMD18 or CMD25, ended by CMD12 or the
  stop token. The drives only ever move a block alone, so the boot's card
  accesses are the same either way; FatFs and USB mass storage move runs.
- **The filesystem is FatFs R0.16.** `resources/FatFs/ff16.zip` is the
  release exactly as elm-chan.org serves it, unpacked by `FetchContent` and
  checked against its SHA-256, which says it is unchanged and keeps the tree
  to our own code. To upgrade, replace the zip and hash and carry our
  settings over.
- **`shared/fatfs/ffconf.h` is the release's with six changes**: code page 437,
  `FF_USE_LFN 1` (static working buffer, `FF_MAX_LFN 255`, CP437 OEM API,
  compiling `ffunicode.c` alongside `ff.c`), `FF_FS_TINY`, `FF_FS_NORTC`,
  `FF_USE_FASTSEEK` and `FF_USE_EXPAND`; exFAT (`FF_FS_EXFAT`) is off.
  `configure_file()` copies it over the stock one - `ff.h` includes it from its
  own directory first - and reconfigures when it changes.
- **Both controllers move a byte at a time, and `src/disk_image.c` keeps one
  sector of each image**, so a sector costs one card access. A written sector
  goes to the card as soon as its last byte is in, so nothing waits to be
  lost at power off. `src/floppy.c` and `src/harddisk.c` each hold an image.
- **Each image keeps a cluster map, FatFs's fast seek**: without it a seek
  backwards walks the chain from the start, and a hard disk seeks backwards
  constantly. It has room for 31 fragments; a more fragmented image goes
  without, shown as `fast_seek` in the report.
- **The card costs 1.5% of `dos-boot`**: 4.8896 seconds against 4.8171 from
  flash. DOS reads 214 sectors, 75ms, about 0.35ms a sector.
- **The invariant holds only off an image identical to `resources`', with no
  hard disk**: a copy of `DISK01.IMG` boots in 2,328,128, but with a file
  added 2,328,239. The hard disk's BIOS and DOS's partition read change the
  boot more: 2,398,153 instructions with a blank drive, 2,415,480 formatted
  with one floppy drive; the second floppy drive adds 757.
- **Code added here can cost the boot without running**: the hard disk made
  the boot 0.85% slower with no image on the card, though the floppy's reads
  got faster. A third of it is guest RAM moving - the images are 8-byte
  aligned, and `.bss` sorts by alignment before name, so they land ahead of
  it - and the rest most likely flash layout. USB mass storage did it again:
  0.69% slower, 5.1043 seconds against 5.0691, with guest RAM where it was
  and none of its code running in the boot, while everything linked after
  `main.c` and `menu.c` moved 3.5KB along in flash.

## The PSRAM

- **8MB, an ESP-PSRAM64H on one-bit SPI, driven by PIO**:
  `pico/common/psram.c` and `psram.pio`, shared with `pico/bench`, on pio1,
  the LCD having pio0. Reads are Fast Read
  (`0x0B`), writes `0x02`; its ID's second byte, known good die, reads
  `0x5D`. It holds the guest RAM SRAM does not - see "Paging guest RAM".
  The report's `psram` group has its state, the self-test's times and what
  has moved.
- **The serial clock is the fastest validated rate the system clock divides to
  evenly: 75MHz, 62.5MHz or 60MHz** (150 and 300MHz give 75MHz; 125, 250 and
  375MHz give 62.5MHz; 240 and 360MHz give 60MHz); any other system clock
  leaves it off as `unsupported_clock`. 83MHz and 125MHz read back wrong.
  75MHz (at 300MHz on both boards and 150MHz stock on the Pico 2) and 60MHz
  (at 360MHz on both boards) passed the self-test, two full-8MB write/readback
  passes (16MB each, zero mismatches), `dos-boot` and `workloads/bench.txt` on
  both a Pico and a Pico 2.
- **Each bit is taken one rising edge late**: the board delays the chip's
  output 12-16ns past the falling edge it changes on, which at 60-75MHz is
  after the next rising edge (6.7-8.3ns on). So a read clocks nine cycles
  before the first bit it keeps (Fast Read's eight dummy cycles and one more),
  with the input synchronizer bypassed, which would add two more cycles. At
  31.25MHz the bit is valid at its own edge, but only just: one in 128KB
  flipped.
- **The state machine moves whole words**, header and data, so the output
  shift register is empty between transactions: a part word left over is
  taken for the next header, desynchronizing every transaction after it.
  Memory's little-endian words are swapped on the way through. Words are
  what let the CPU keep up with the wire without DMA - shifting a byte at a
  time and realigning it in software took 120us for 512 bytes at 62.5MHz
  (against 76us read and 74us write on the wire). 512-byte self-test times:

  | serial clock (sys_clk) | Pico read / write | Pico 2 read / write |
  | --- | --- | --- |
  | 75MHz (300MHz) | 81 / 71us | 72 / 65us |
  | 62.5MHz (250MHz) | 94 / 83us | 86 / 78us |
  | 60MHz (360MHz) | 94 / 85us | 87 / 80us |
- **Interrupts are off for each burst.** One taken part way through holds
  chip select low past 8us while the state machine stalls on its FIFO: with
  them on, writing 2MB of noise and reading it back found 66 bad words and
  ran a transfer past its timeout, USB's interrupt the likely one. With them
  off, two runs of 4MB each found none. A burst is at most 5us, which is the
  most an interrupt waits.
- **A transfer holds chip select at most 32 bytes**, 4.0us at 75MHz, 4.8us at
  62.5MHz and 5.0us at 60MHz with the command: the chip must see it raised
  within 8us to refresh itself. Bursts are aligned to 32 bytes, so none
  crosses the chip's 1KB pages.
- **Every wait is bounded**, 100us a transfer; a timeout restarts the state
  machine and turns the PSRAM off as `timed_out`. Bringing it up is the
  overclock's pattern besides, with the watchdog armed and a marker in RAM
  startup does not clear, so a hang nothing foresaw starts the next boot
  without it, as `skipped_after_hang`.
- **It costs the boot nothing it runs**: 5.0459 seconds against 5.0644 on
  master, the DOS330 VM, three runs each - flash layout.

## Paging guest RAM

- **A VM that fits in `kPicoGuestSRAMSize` holds its RAM directly in SRAM** -
  up to 128KB on a Pico and 384KB on a Pico 2 - with no paging, whether or not
  the PSRAM is up. Above `kPicoGuestSRAMSize`, such as the default 640KB, all
  of the VM's guest RAM is paged when the PSRAM is up: 128KB of SRAM frames on
  a Pico and 384KB on a Pico 2, with PSRAM behind them, through the core's
  `YPlatformConfig.paged_memory` (`core/AGENTS.md`). `pico/common/pager.c`
  does the paging, and the SRAM given to the guest is in
  `pico/common/boards/<board>/yax86_pico.h`, a header per board so each board
  has its own. Both are shared with `pico/bench`, so that it measures what runs
  here. The pager brings a page into a frame when the guest first touches it,
  from PSRAM, or as zeros if it has never been written back, and takes frames
  back by the clock algorithm, writing a page back only if it was written. The
  report's `paging` group has `guest_ram_kb`, the counts and `fault_us`, the
  time in the fault handler.
- **384KB on a Pico 2 is chosen by the PicoCalc workloads** at 250MHz, and is
  also the largest 16KB BIOS memory block that fits in the 512KB main SRAM bank
  alongside video memory, the SDK, USB and the runtime (513,748 of 524,288
  bytes, leaving 10.3KB above `.heap`, matching a Pico's 11.0KB at 128KB):

  | guest SRAM | frames | seven commands | seven faults | Word session | Word faults | Word's pages in |
  | --- | --- | --- | --- | --- | --- | --- |
  | 128KB | 512 | 97.6s | 1.1% | 55.7s | 2.0% | 18,875 |
  | 256KB | 1,024 | 95.8s | 0.4% | 54.3s | 1.0% | 7,916 |
  | **384KB** | **1,536** | **95.5s** | **0.1%** | **54.1s** | **0.7%** | **4,854** |
  | 392KB | 1,568 | 95.5s | 0.1% | 54.3s | 0.7% | 4,803 |

  392KB is the largest 4KB-aligned size that links (522,004 bytes, 2.2KB
  headroom; 396KB overflows): it saves nothing measurable over 384KB, and
  GLaBIOS probes conventional memory in 16KB blocks (`ES:0000` and `ES:2000h`),
  so on a bare Pico 2 those extra 8KB go unseen (while 394KB maps `0x62000`
  without the rest of the 400KB block, making GLaBIOS size unmapped memory).
  These frames are where SRAM for placing more code in RAM or growing the decode
  cache would come from, and the 256KB row is what giving back 128KB costs.
- **Pages are 256 bytes**, measured on the device with `pico/bench`'s
  PicoCalc workloads, the share of processor time in faults:

  | page | seven commands | Word session | Word's pages in |
  | --- | --- | --- | --- |
  | 256 bytes | 0.6% | **1.3%** | 17,502 |
  | 512 bytes | 0.7% | 2.8% | 21,360 |
  | 1KB | 1.0% | 6.9% | 29,380 |

  A fault moves a whole page through the PSRAM at about 0.18us a byte, and
  more of a large page is never used, so fewer bytes moved beats fewer
  faults. Smaller pages cost nothing measurable where nothing faults: the
  DOS330 boot took 6.305, 6.320 and 6.346 seconds. The page table is 2 bytes
  a page, 5KB at 256 bytes; 128 bytes' 10KB is more than the SRAM has spare.
  Traces on a desktop had already ruled out 4KB, which thrashes 128KB of
  frames.
- **No guest RAM is held directly in SRAM.** Holding the first 64KB there,
  under the CPU's direct data window, with the other 64KB as frames, came
  out even on the seven commands with 512-byte pages, 179.0 seconds of
  processor time against 179.7, and more than doubled the Word session's
  share in faults, 2.8% to 6.0%. The programs' code and data are above
  64KB, so it sped up little of what they do, and it left half the frames.
- **Without the PSRAM, or after a crash, a VM asking for more than
  `kPicoGuestSRAMSize` is capped to 128KB of SRAM on a Pico and 384KB on a
  Pico 2**, held directly, and the message row says `Using <got>K of <asked>K:
  PSRAM is not available` or `the last start crashed`. A hard fault on either
  core reboots the board through `isr_hardfault()`, which replaces the SDK's
  breakpoint, and leaves a marker in RAM startup does not clear; the start
  after it pages nothing and reports `off_after_fault`. Paging is the newest
  code a fault could come from, and a board that halts on one needs its cable
  replugged.
- **The runtime reads the BIOS data area through the memory map**,
  `GuestRAMByte()`, since with the PSRAM it is paged.

## The speaker

- **The PC speaker plays on both speakers** from `src/speaker.c`. The core
  reports a square wave's frequency, or 0, and one PWM slice makes exactly
  that: GP26 and GP27 are its two channels, the period set to the tone and
  both duties to half. The registers are written only when the tone changes.
- The divider is the smallest that lets the 16-bit counter reach the tone,
  so the PIT's lowest, 18Hz, plays - a divider of 212 at 250MHz. Above 20kHz
  is played as silence, unheard anyway.
- **A tone starts and stops at the batch it was set in**, moving each edge by
  up to a batch, about 10ms: inaudible in a tune, but a click a few
  milliseconds long comes out the wrong length.
- The report's `speaker` group has the tone asked for, the tone played -
  how a test checks it without listening - and the number of changes; the
  POST beep is two.
- Clicks and digitized sound made by toggling the speaker bit cannot play:
  the core reports a frequency, not the speaker line - see
  `YPlatformConfig.set_pc_speaker_frequency`.

## The status rows

- **Two rows of the 4x10 font at the bottom of the panel**, composed by
  `src/status_bar.c` on core 0 and drawn by core 1, which draws only the
  rows that changed. A line a pixel high in dark grey, two pixels above
  them, sets them off from the guest's screen; the rows between are black.
  They hold what is worth a glance and no more - a status bar that fills
  its space with what rarely matters is one nobody reads.

  ```
  Inserted GAMES.IMG in FD2                                              <- messages and keys
  DOS330         FD1  FD2 ■HD1             CAPS                   ▌▌▌▌▌ 100%  <- the machine
  ```

- **The machine's row, at the bottom edge**: the VM's name; its drives;
  the guest BIOS's lock and insert flags, at `0040:0017` - a PC/XT
  keyboard has no lights - each shown only while it is on; and the battery.
- **A drive is its label alone**, grey after a blank space, and while it is
  in use - for 0.2 seconds after a sector is read or written - a green full
  block before it and the label bright white, as a PC's front panel lights
  a drive. Drives follow each other a space apart, so a light does not run
  into the drive before it, and a drive the machine does not have -
  floppy disk 2 disabled, a hard disk with no image - is left out. The
  images' names are on the status page and in a VM's configuration: they are mostly
  `fd1.img` and `hd1.img`, and not worth the row.
- **The battery is five cells, a fifth of a charge each**, a cell for each
  fifth begun - 78% is four - in green, yellow below half and red below a
  fifth, then the percentage and `+` while charging. A cell is code page
  437's left half block, which leaves two columns between cells; full
  blocks, and small squares, run together into a bar in the 4x10 font,
  where they fill the cell's width. The battery comes from the keyboard
  controller's register `0x0B`, which the key FIFO poll reads every ten
  seconds in its place. The controller measures it every 20 seconds, and
  answers 0% with no battery, which is shown as no battery.
- **The messages row** shows a message four seconds at a time; the menu's
  keys while it is open, or a problem in their place until the next key; and
  otherwise, while a VM runs, the menu's own key, `Shift+Shift=Menu`, dim.
  Shift is spelled out: the arrows that stood for it read as the up arrow
  key.
- **Each mode composes its own status rows**, and `src/status_bar.c` has
  what both have in common, knowing neither mode: putting text, keys and the
  battery on a row, the problem any screen can show, and sending the rows to
  core 1. `src/launcher_status_bar.c` shows the problem or the keys of the
  screen showing, and the battery. `src/emulator_status_bar.c` shows the
  messages, the drives, the locks and the battery. Each mode's update
  composes the rows again only when what they show has changed, and keeps
  its own copy of that to compare.
- **A problem the launcher shows is cleared as it hands over to the
  emulator**, since the emulator's rows have nothing to clear it with. A
  `boot_default` that cannot be saved as a VM starts shows on the
  launcher's rows as a problem, for as long as a message would, before the
  VM starts.
- **Keys are labeled as MS-DOS's own programs label them**, `Key=Action`
  pairs two spaces apart - `↑↓=Move  Enter=Select  Esc=Back` - the action
  brighter than the key, so the two read apart in the 4x10 font.
- **Left off**: a warning when the VM falls behind real time, which nobody
  can act on; the guest's time of day, which with no clock to set it from is
  the time since the boot; and the locks that are off.
- **While the list of VMs shows at power on** there is no guest and the
  menu key does nothing, so the machine's row has only the battery.
- **They are composed ten times a second**, so that a light comes on while
  its drive is in use, and composing is skipped while nothing they show has
  changed. Composing every time cost the boot 0.74% against master; skipping
  it, 0.42%, within 0.06% of composing once a second.
- The status page in the menu has the lines of figures the panel used to
  show at all times, with the drives split over two of them.

## The menu

- **Both Shift keys held together open it**, which nothing in DOS does and
  typing never does, and close it again. `src/emulator.c` watches for them,
  whether the menu shows or not.
- **The menu is screens**, as launcher mode's pages are, through
  `shared/ui/screen.h`. `src/emulator_menu_screen.c` is the main page, and opens
  the others: `shared/ui/floppy_drive_screen.c` for each drive,
  `shared/ui/vm_speed_screen.c` for Speed, `shared/ui/status_screen.c` for
  Status, and `shared/ui/question_screen.c` for Reset and Power off. A drive's
  page opens the browser, `shared/ui/browser_screen.c`, which launcher
  mode uses too.
- **The menu works on the emulator session**, `src/emulator_session.c`,
  which is how its pages see and change the emulator. `src/emulator.c`
  holds it, and each page passes it to the pages it opens, as the
  launcher's Manage VMs pages pass the `VMManager`. The session delegates
  floppy disk insert, eject, and `vm.cfg` persistence to
  `shared/vm/floppy_session.c`. Inserting a disk closes the menu.
- **Reset and Power off only decide**: a question answered yes closes the
  menu with an `EmulatorMenuExit`, and `src/emulator.c` carries it out.
- **The status page's lines are the emulator's**: `src/emulator.c` passes a
  `StatusScreenConfig` whose `describe` callback fills `g_status_lines` right
  before each draw, and `shared/ui/status_screen.c` redraws them every
  second. `System` shows the clock in use (with `(trial)` during a non-default
  clock's 30-second trial or `(reverted)` after a revert), the LCD rate,
  keyboard firmware, key count and guest RAM. `Display` starts with the
  adapter, `CGA` or `MDA`. `Floppy` has
  each floppy drive with its type and the sectors it has read and written
  (`FD1 360KB: 120r 0w  FD2 1.44MB: 5931r 3018w`), and `Hard disk` the hard
  disks with their size in MB the same way, then the time all the drives have
  spent on the card (`HD1 10MB: 812r 34w  card 0.412s`). Words in place of `r`
  and `w`, or the drives on one line, run past the box's right edge with two
  drives busy.
- **A list box is a box that lists items, one of them selected**: most
  screens, and the menu's pages. `shared/ui/list_box.c` has what they share:
  moving the selection, scrolling a long list, and drawing the items. A
  screen keeps a `ListBox`, the item selected and whether it is out of
  date. It hands the list box each `UIKeyEvent` with `ListBoxHandleKeyEvent()`,
  which ignores releases, moves the selection and returns a `ListBoxAction`:
  whether the key selected the item or went back. The screen's `Screen.is_dirty`
  points at the list box's flag, which a key that moves the selection sets. A
  screen with keys of its own checks `event.is_pressed`, handles its own keys,
  and hands the rest to `ListBoxHandleKey()`: the name being typed, Backspace up
  a folder in the browser, Esc ignored on the list.
- **The file browser both modes use is `shared/ui/file_browser.c`**
  (wrapped by `shared/ui/browser_screen.c`), which says
  which image was chosen and leaves what to do with it to its user.
- **The VM is paused while it is open**: no batches run and no frames
  are drawn, and on closing, pacing starts again from the present rather
  than running flat out to catch up. The time is `paused_us` in the report,
  and counts as neither busy nor waited. The guest's clock stands still.
- The guest has seen both Shift keys go down when the menu opens, and would
  not see them come up while the menu has the keyboard, so they are released
  to it then.
- **It is a box drawn over the guest's screen**, white on blue in code page
  437's double lined box, a page at a time:
  - the main page: Floppy disk 1; Floppy disk 2, with a second floppy
    drive; Speed (`4.77MHz` or `Max`, via `shared/ui/vm_speed_screen.c`, switching
    the running VM's speed for the session without overwriting `vm.cfg`);
    Status; Reset; and Power off, with a list of VMs to go back to.
    Esc closes the menu.
  - a drive's page: what is in the drive, and Swap disk image and Eject, or
    Choose disk image alone while it is empty;
  - the browser;
  - the status page;
  - a question before a reset or a power off.

  An item that opens another page ends in a `>`. Up and Down move, Enter or
  Space selects, and Esc or Backspace goes back.
- **The browser starts in the folder of the image in the drive**, with it
  selected. Otherwise it starts in the folder of the image in the other
  drive, since the next disk of a set is likely beside it, or else in
  `yax86`. Each image in a drive is marked with its drive. Enter opens a
  folder, or inserts an image and closes the menu. Backspace goes up a
  folder, with the one left selected, and from the root back to the drive's
  page. Page Up and Down move a page.
- **A box of a new size has the guest's screen drawn in full under it
  first**, and closing draws it in full, so nothing of a box is left behind.
  The menu's screens draw into the box the loop hands them, and
  `DrawMenu()` in `src/emulator.c` sends it. If core 1 is still drawing a
  frame, the box waits for a later pass.
- **Reset and Power off restart the board** with `watchdog_reboot()`, so
  every start begins from the same state, and leave a note for the start
  after it: Reset starts the same VM again at once, without the list, and
  Power off shows the list with that VM highlighted and no countdown,
  whatever `boot_delay` says. A VM that no longer reads leaves the list
  waiting with its problem. What the guest wrote is already on the card.
- **The note is in RAM startup does not clear**, as the overclock's marker
  is, so it survives the reboot but not a power cycle. The start after clears
  it before acting on it, so a later reboot - picotool's, or
  the power button's - starts as from power on. Power off is offered only
  with a VM, since without a card there is no list: Reset then reboots to
  the built-in floppy with no note.
- **A test drives it as a hand would**, with `key shift press`, `key rshift
  press` and their releases, and checks it with `screenshot`; the report's
  `menu` group says whether it is open and which page shows. Keys from `key`
  and `type` wake a dark display and have their waking press swallowed as a
  physical key does, so a script running against a board that may have idled
  past `display_timeout` should check `[display] on` in `report` first (and tap
  a harmless key to wake it if off).
- **A change to the menu or the list at power on is checked against master
  on the board, screen by screen.** Build master's image and the branch's,
  and with each: boot DOS330, walk the same pages with `key`, and take a
  `screenshot` of each. Compare each pair with ImageMagick's `compare -metric
  AE`, which counts the pixels that differ. A change meant to change nothing
  shows nothing, but the Status page's measured times; anything else is a
  change to explain in the PR.
  - The walk covers the menu and each of its pages: a drive's page, the
    browser, Status, and the questions before Reset and Power off. Then,
    powered off to the list: the list itself, Manage VMs, a VM's page, the
    New VM form and a drive's, the video adapter's and the memory's choices on
    it, USB mass storage, Settings, System clock, Font, Display timeout and
    Boot delay.
  - It only looks and backs out, with Esc or Cancel, so the card is as it
    was. Pages reached only by acting, such as copying or exporting, need a
    VM or an image made for the test, and deleted after.
  - Leave the board on master's image afterwards, at `A>`.

## The USB device

- **The PicoCalc is one USB device with three functions**, described in
  `src/usb_descriptors.c`: the serial port (CDC, interfaces 0 and 1), which
  `pico_stdio_usb` drives; picotool's reset interface (2), from
  `pico_usb_reset`; and a card reader (3), mass storage, in
  `src/usb_storage.c`. The serial port and the reset interface are described
  as `pico_stdio_usb` describes them, with the SDK's vendor and product
  IDs, so a host finds `/dev/ttyACM*` (`/dev/cu.usbmodem*` on macOS) and
  `picotool reboot -f` works as before.
- **A third function means describing the device here**, which
  `pico_stdio_usb` allows only once the application links `tinyusb_device`
  itself - and then it turns off three things it otherwise does: starting
  TinyUSB, running `tud_task()` from a low priority interrupt, and the reset
  interface. `CMakeLists.txt` turns each back on. **Without the first two
  the board never appears on USB**, so neither picotool nor the 1200 baud
  reset can reach it, and only BOOTSEL - the Pico's button held while the
  cable goes in - brings it back. Before flashing a change to any of this,
  check the image still calls `tusb_rhport_init` from `stdio_usb_init`.
- `src/tusb_config.h` configures TinyUSB, and is found ahead of the one
  `pico_stdio_usb` carries, which configures nothing for an application
  that links TinyUSB.
- **The card reader is always there, and empty until the list at power on
  shares the card**: TEST UNIT READY answers NOT READY, MEDIUM NOT PRESENT,
  so a host sees a removable disk with no media - `sdX` on Linux, 0B. Being
  there from power on is what lets it take a card later without the device
  going away, which would take the serial port and the reset interface with
  it. Linux asks every two seconds, and sees a card shared within that.
- **USB mass storage is reached only from the list at power on**, never
  while a VM runs: nothing has the card open there, and no guest holds a
  copy of a disk's FAT that the host could change under it. Its row, USB
  mass storage, opens a page with Entire SD card, which unmounts the card's
  volume - `DiskImageUnmountCard()` - and exports it, and Disk image, which
  opens the browser on `yax86` listing floppy and hard disk images alike,
  each marked which, and exports the one chosen.
- **The words are the technical ones**, for a project whose users are at
  home with them: the PicoCalc is a USB mass storage device, it exports the
  card or an image to the host, which mounts and ejects the volume, and
  taking it back before then is an unsafe disconnect.
- **An image on USB is its own disk**: a floppy is a FAT12 volume with no
  partition table, which a computer mounts whole, and a hard disk has its
  table, with the first partition starting at `sectors_per_track` sectors in
  for the computed geometry (17 up to ~136MB, 63 above that, or whatever its
  partition table specifies for an image partitioned elsewhere). The card stays
  mounted, and the
  image is read and written through `DiskImage` a run of sectors at a time,
  `DiskImageReadSectors()` and `DiskImageWriteSectors()`, which FatFs hands
  to the card whole as far as a cluster goes, found through the fast seek's
  map - and closed on disconnecting. Through the drives' byte at a time
  instead, each sector written was read first, and writing ran at 137KB/s.
  The browser shows no "in FD1": at power on the drives have no images.
  The page while it exports shows what is exported and its size, the
  host's state and what has moved; Disconnect asks first if the host has
  the volume mounted and has not ejected it,
  then mounts the card again and reads the VMs and settings afresh, showing
  the list without counting down. The report's `usb` group has the same.
- **The computer reads and writes the card's own blocks**, its partition
  table and FAT volume, in the USB callbacks, which pico_stdio_usb's task runs
  from a low priority interrupt. They cannot leave the card to the main loop:
  TinyUSB's task drains its queue before it returns, and a callback that
  answers "not yet" is queued again at once, so the interrupt would spin and
  the main loop never run. Nothing else touches the card while it is shared,
  and the main loop only flips whether it is, which the interrupt, preempting
  it, always sees whole.
- **A transfer is 8KB, sixteen blocks, a callback**
  (`CFG_TUD_MSC_EP_BUFSIZE`), each one CMD18 or CMD25. Writing 8MB to a file
  on the card ran at 609KB/s and reading it 720KB/s; to an image, 614KB/s
  and 688KB/s. A block a command, it was 246 and 605KB/s, and an image 137
  and 492KB/s.

  | buffer | card read | card write | image read | image write |
  | --- | --- | --- | --- | --- |
  | 4KB | 711 | 568 | 682 | 572 |
  | 8KB | 720 | 609 | 688 | 614 |
  | 16KB | 721 | 636 | 691 | 644 |

  16KB gains writes 4.5% more for another 8KB of RAM.
- **USB is what is left**: `read_us` and `write_us` in the report are the
  time on the card, against the computer's whole transfer. Reading 48MB the
  card took 19.7 of 58 seconds, about 2.4MB/s against 24MHz's 3MB/s, and
  USB, at full speed, the rest, about 1.05MB/s. The two take turns - TinyUSB
  asks for the next transfer only once the last is sent, and 0.18 has no
  asynchronous MSC calls - so overlapping them, worth up to about 1MB/s
  each way, would mean running TinyUSB's task some other way.
- Each write has reached the card before its callback returns, so
  SYNCHRONIZE CACHE has nothing to do.
- **The card's size** is read from its CSD register (CMD9) when it is
  brought up - `SdcardGetNumBlocks()`, `sd_blocks` in the report - as the
  reader has to say how many blocks it holds. FatFs never needed it.

## Commands over USB

- **A host drives the runtime with debug commands on the same serial port.**
  Each is a logfmt line, such as `id=7 cmd=screen`. The answer is
  `kind=reply` lines with that id, the last with `status=ok`, or
  `status=error` and an `error`.

  | command | does |
  | --- | --- |
  | `ping` | answers, and nothing else |
  | `report` | a line for each group of facts: the system's, then the mode's |
  | `screen` | the mode and the cursor, then each row's characters as hex - and with `attrs=true`, their attributes |
  | `screenshot` | the panel read back, 320x320 in RGB565, as runs of one color in hex |
  | `key name=... [state=press\|release]` | presses, releases or, by default, taps a key by name |

- **`src/debug_command.c` reads the commands and answers the common
  ones**, the commands that mean the same in every mode: `ping`, `key` and
  `screenshot`. Each mode answers its own, `report` and `screen`, and passes
  any other to `DebugCommandRunCommon()`. A mode's report gives the
  system's groups first, with `DebugCommandReportSystem()`: `system` (with
  `sys_clk_khz`, `overclock`, and either `clock_trial` or `clock_revert` and
  `reverted_from_khz` when reverted),
  `psram`, `stack`, `usb`, `keyboard` and `speaker`, facts that hold in any
  mode. Then it gives its own. The emulator's, which `src/emulator.c`
  answers, are the VM's `paging`, `boot`, `display`, starting with
  `video_adapter`, `fd1`, `fd2`, `hd1`, `hd2`, `vm`, `menu`, `speed` (`mode`,
  `cycles_per_pit_tick`, `cpu_hz`, `cycles`) and `pacing`. The
  launcher's are `display` with whether it is on, its timeout and the font,
  `vm` with the number of VMs, and `menu` with whether it is open, the page
  showing, `boot_delay` and `system_clock_mhz`; and
  as no guest runs yet, its `screen` answers `no_guest`, which `debug.ts`'s
  `wait` takes as no match yet.
- **`src/init.c` initializes the system at startup**, after `main()` has
  painted the stacks: USB serial, the clock, the PSRAM, the logs, the LCD,
  the keyboard controller and the speaker. What it found is an
  `InitStatus`, which `main.c` holds, and the report's `system` group and
  the status page give.
- **Commands are read once a batch without waiting**, up to 64 bytes, and run
  between batches. With nothing sent, the poll costs about 6us a batch. Time
  spent on commands while the VM runs is `command_us` in the report.
- **A screen row is hex**: a row of box drawing characters escaped as logfmt
  is 320 characters, past the logger's 256-byte line.
- **`key` is the only way in, so a host can do exactly what a hand on the
  keyboard can.** A key is the controller's: a character names the key that
  types it, and `shift`, `ctrl` and `alt` are keys, so `A` is Shift around a
  tap of `a`. Typing text is the host's job. Nothing can send a key the
  PicoCalc lacks, so no test does what a user could not.
- **A key goes through the keymap, one event a batch**, from the queue in
  `src/typing.c`, in a batch the real keyboard had none. The reply comes
  once it is queued, not once the guest has it: a test waits for the key's
  effect on the screen. A full queue refuses with `queue_full`, queuing
  nothing, and `debug.ts` resends - though a host typing a key at a time
  never gets there: a queue cut to two events refused nothing.
- **A screenshot is the panel's frame memory read back**, so it shows what
  the panel holds, drawn right or wrong. Core 1 owns the panel, so it reads
  and replies, drawing nothing for the half second it takes - frames due
  meanwhile count late. The read goes through the SPI block at 6MHz (the
  datasheet's read cycle is 150ns), the pins handed over from PIO and back.
  The panel answers in the format it is written in, RGB565, after a dummy
  byte.
- **A screenshot is sent as runs of one color**: `runs=` lines of six hex
  digits a run, the RGB565 color then the length less one. A text screen is
  29KB of runs against 205KB of pixels. A pixel at a time it took 1.41
  seconds - 0.33 reading, 0.34 formatting, 0.73 sending 546KB - and as runs
  about half a second, mostly the read, which the panel bounds. An index of
  recent colors, as QOI keeps, would halve the data again but save little
  time; deflate needs RAM the board lacks.
- **`tools/debug.ts` drives the T-Deck's runtime too** (`esp32/tdeck/AGENTS.md`),
  which answers the same commands through `shared/debug/debug_protocol.h`: it
  picks the kind of board attached, or `--board`. The client lives beside the
  C protocol in `shared/debug/client.ts`, so changing a command's reply
  changes both in one place.
- **`tools/debug.ts` is the host's side**: `screen`, `screenshot FILE.png`,
  `type`, `key`, `wait`, `report`, `ping`, or `run` with a script of them, a
  step a line. `type` sends the keys that type its text, Shift included.
  `wait` polls the screen until a regular expression matches, a graphics mode
  counting as no match yet; a timeout fails the script, which makes it a
  test:

  ```
  type CLS\r
  wait ^A> *\n(?![\s\S]*\S)
  type DIR C:\r
  wait bytes free
  ```

  A wait sees the whole screen and can run before the guest has the keys, so
  wait for something only the new input produces - after CLS, the prompt
  alone on a blank screen, not any prompt. The port is opened once a session;
  one already there is used at once, and one that just appeared after a
  flash gets 800ms to settle. With more than one Pico connected, pass
  `--serial <serial>` or set `YAX86_PICO_SERIAL` (useful for a shell session
  or `debug.ts run` script); with no serial given and more than one board
  connected, `tools/debug.ts` exits non-zero listing each board's serial
  number and chip (`RP2040` or `RP2350`), while a single board needs no flag.
- **A command goes out with a newline before it as well as after.** A tty
  opens with echo on until it is made raw, so what the board says then - to
  `shared/serial.ts` before it is raw, or to `stty` or anything else that
  opens the port - is echoed back without its line end. The next command was
  read as the rest of that line and lost, two runs in five. The leading
  newline ends the echo's line instead; the board answers it with an error
  under id 0, which nothing waits for, and ignores empty lines.

## The 4x10 fonts

- 80 columns in 320 pixels is four pixels a character, and a 640-pixel text
  screen shrunk to fit is unreadable. What works is a font drawn for the
  cell - C64 80-column software used 4x8.
- `shared/fonts/font_4x10.c` holds four complete code page 437 fonts of that size,
  chosen by `font` in `yax86/yax86.cfg` or from the list at power on (`Font`),
  for both the guest's text modes and the menu and status rows:
  - `ymini` (Ymini, the default): 3+1 glyphs (three columns of ink and a
    blank fourth column) drawn for this cell, with 7-row capitals and digits.
  - `atari800` (Atari800): 3+1 glyphs with 6-row capitals, from Atari800's
    4x8 font.
  - `miniwi` (Miniwi-8): 3+1 glyphs with 5-row capitals, from miniwi-8.
  - `creep` (Creep): 4-column glyphs, rugosi's ASCII range from
    picocalc_runCPM and Serg Podtynnyi's rest of code page 437.

  Where each font's glyphs come from, and under which license, is at the top
  of `shared/fonts/font_4x10.c`.
- Every glyph outside the box drawing range sits one row lower than the box
  drawing ones, leaving a blank row between lines of text while box drawing
  fills the cell and joins. The shift is in the table, so each is a plain
  font. The three glyphs using the bottom row - `0x02`, `0x0F`, `0x16`,
  cell-filling patterns - are not shifted.
