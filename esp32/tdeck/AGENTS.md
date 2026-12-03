# esp32/tdeck - the T-Deck runtime

The runtime for the LilyGO T-Deck Plus (#215), Phase 2: an IBM PC/XT booting
MS-DOS 3.30 from the floppy in flash, on the panel in 80 columns, typed on
the T-Deck's keyboard and trackball, and driven over USB by
`pico/picocalc/debug.ts`. No SD card, VMs, menu, speaker or battery yet.

Like the other hosts it uses only the core's public interface. Read
`esp32/bench/AGENTS.md` for the board, the build and the USB port, and
`pico/picocalc/AGENTS.md` for the debug commands, which this answers the same
way.

## Building and running

```sh
export IDF_PATH=~/esp/esp-idf-v6.1.1
./esp32/tdeck/build.sh                  # build-esp32/tdeck
./esp32/tdeck/flash.ts                  # no button pressed
./pico/picocalc/debug.ts screen         # finds the T-Deck by its USB IDs
./pico/picocalc/debug.ts type 'DIR\r'
./pico/picocalc/debug.ts screenshot screen.png
```

- **`debug.ts` drives it as it drives a PicoCalc**: `ping`, `report`,
  `screen`, `screenshot`, `key`, and `type`, `wait` and `run` built on them.
  It picks the board kind attached - `--board tdeck` when a PicoCalc is
  attached too - finding the T-Deck through `esp32/common/serial.ts`.
- **`type` sends each character whole on a T-Deck**, where on a PicoCalc it
  holds Shift around the ones that need it: the T-Deck types symbols with
  Sym, so the board works out the keys - `!` is Sym and B, `\` Sym, Shift
  and G - and presses them through its own keymap, as a hand would.
- **The boot is `dos-boot`'s**: Enter answers DOS's date and time, as on the
  bench and the PicoCalc, and the idle skip goes on at the prompt. It reaches
  `A>` in exactly the bench's 2,397,216 instructions and 28,668,651 cycles at
  640KB, in 3.31 seconds of processor time against the bench's 3.26 - drawing,
  the keyboard and the console on the other core. The report's `boot` group
  has the counts.

## How it is put together

- **The emulator runs on the second core** (`main/emulator.c`), a task at
  high priority, paced to real time between 48,000-cycle batches, sleeping on
  a 1ms FreeRTOS tick when ahead and dropping what is more than 100ms behind.
  Between batches it takes keys, runs commands, and hands over a frame 60
  times and the status row 10 times a guest second.
- **The display and the keyboard run on the first core**, each a task, with
  the console's interrupt. The emulator's task hands the display what to draw
  with a flag only it sets and only the display's task clears, as the
  PicoCalc's cores do, so neither waits.
- **Guest RAM is 640KB directly in the PSRAM**, as `esp32/bench` measured it
  costs nothing on the boot.
- **Internal RAM is tight**: the 150KB frame buffer, the machine and the
  render copy did not fit beside IRAM until the render copy's video memory
  moved to the PSRAM and the emulator's stack to 8KB. The panel is cleared at
  startup from the frame buffer, not a buffer of its own: a static one for
  that alone held 25KB for good. The report's `system` group has the
  internal heap, 93KB free, and stack left.

## The display

- **The guest's screen is rendered into a frame buffer in RAM, and the rows
  that changed are sent to the panel** by SPI DMA at 40MHz, in 40-row
  transfers. Text is 320x225 in the 4x9 font; a graphics mode's 640x200 is
  drawn 320x200, two pixels to one, a pair blended. **A frame shorter than
  the last has the rows below it cleared**: the core redraws a new mode's
  whole frame and nothing past it, so going from text to graphics left the
  last 25 rows of text standing. Checked with DEBUG setting mode 4 over a
  full text screen.
- **The panel cannot be read back** - its ID command answers `FF` - so a
  screenshot is the frame buffer, 320x240, sent in the PicoCalc's
  `rgb565_runs`: what was drawn, which a fault on the way to the panel would
  not show.
- **Landscape is axes swapped and X mirrored, with color inversion on**,
  checked by eye on the device.
- **The fonts are 4x9**, `main/font_4x9.c`, generated from
  `pico/picocalc/src/font_4x10.c` by `generate-fonts.ts`, which says how; run
  it again after a change there. ymini is the default, the most legible on
  the panel (#215); atari800 and miniwi worked at 4x8 and 4x9 too.
- **The panel turns off after 120 seconds with no key**, against burn-in
  from a static DOS screen, as a PicoCalc's `display_timeout` does by
  default: asleep, its backlight off. Nothing is handed to the display while
  it is off; what changes waits in the live state and the first frame after
  draws it. A key wakes it, from the keyboard or a host alike, and its press
  is swallowed with its repeats and release, so waking never types into a
  screen nobody could see; a key held from before still comes up in the
  guest. The report's `display` group has `on`, `timeout_s` and `blanks`.
  There is no setting for the timeout yet.
- **The status row is the last nine rows**: the machine, the layer keys and
  modifiers held - the T-Deck has no lights for them - and the guest's locks
  while on.

## The keyboard

- **The keyboard controller is read in raw mode** (`0x03`): five bytes, a
  column each, a bit a held key, every 10ms on the first core. The stock
  firmware on the development unit answers it; LilyGO added it on
  2025-06-12, and older units need the controller reflashed. Raw mode is asked
  for again every two seconds, in case the controller restarted into key mode.
- **The matrix has no diodes and ghosts**: Q, E and W held read S too. A
  press that completes a rectangle - two held keys sharing its column, two
  its row - is held back until it no longer does, counted as `ghost_holds`.
  Two-key chords always come through. Ctrl+Alt with X, V, B, `$`, Left Shift,
  F, J or K does not.
- **The trackball is a pulse per step on each direction's pin**, counted
  on both edges by interrupt; four edges make a step, which felt right on
  the device.
- **`main/keymap.c` has the layout**, at the top of `main/keymap.h`: Mic is
  Ctrl; `$` held is Fn, for F1 to F10, Tab, Del, Ins, the locks, Ctrl-Break
  and, with the trackball, Home, End, Page Up and Down, and tapped alone
  types `$`; Sym types the symbols printed on the keys; Sym and Shift the
  PC's other symbols. A symbol goes as the PC key that types it, with Shift
  pressed or let go around it; a held key repeats from 500ms, ten a second.
  **A repeat taps its PC key afresh**, working Shift out each time, rather
  than replaying what the press sent: replayed, a Sym+Shift symbol whose
  Shift came up while it repeated pressed Shift again with nothing to let it
  go.
- **A key from a host goes through the same keymap**: `key` names a PC key,
  a character or a T-Deck key, and the board queues the physical keys that
  type it, taken one a batch when the keyboard has none.
