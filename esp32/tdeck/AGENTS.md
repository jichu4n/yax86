# esp32/tdeck - the T-Deck runtime

The runtime for the LilyGO T-Deck Plus (#215): an IBM PC/XT booting a VM from
`yax86/vm` on the SD card (or the MS-DOS 3.30 floppy in flash when none is
present), on the panel in 80 columns, typed on the T-Deck's keyboard and
trackball, with the PC speaker, the battery on the status row, both backlights,
an in-VM menu (`shared/ui/`), and driven over USB by `tools/debug.ts`. The SD
card mounts via FatFs R0.16 (`shared/fatfs/ffconf.h`, `shared/fs/`), reads
`yax86/yax86.cfg` (`shared/config/`), discovers VMs and parses `vm.cfg`
(`shared/vm/`), and attaches SD-backed floppy and 10MB hard disk images
(`shared/disk/`), with a startup VM launcher, `Manage VMs`, `USB mass storage`,
and `Settings`.
The radio, GPS, touch panel and microphone are out of scope (#215).

Like the other hosts it uses only the core's public interface. Read
`esp32/bench/AGENTS.md` for the board, the build and the USB port, and
`pico/picocalc/AGENTS.md` for the debug commands, which this answers the same
way.

## Building and running

```sh
export IDF_PATH=~/esp/esp-idf-v6.1.1
./esp32/tdeck/build.sh                  # build-esp32/tdeck
./esp32/tdeck/flash.ts                  # no button pressed
./tools/debug.ts screen                 # finds the T-Deck by its USB IDs
./tools/debug.ts type 'DIR\r'
./tools/debug.ts screenshot screen.png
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
  `A>` in exactly the bench's 2,397,746 instructions and 28,674,947 cycles at
  640KB, in 3.17 seconds of processor time against the bench's 3.12 - drawing,
  the keyboard, the speaker and the console on the other core. The report's
  `boot` group has the counts.
- **`backlight`** is a debug command of the T-Deck's own for overriding the
  display and keyboard backlights directly without touching `yax86.cfg`:
  `id=1 cmd=backlight display=8 keyboard=128`, either or both; `debug.ts` has
  no verb for it, so it goes raw.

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
- **A logger is used from one task only**: it builds a line in an unlocked
  buffer of its own, and only the write to the console is locked. The
  emulator's, the display's and the startup task's each have one
  (`main/console.h`); work moved to another task takes that task's.
- **Guest RAM is 640KB directly in the PSRAM**, as `esp32/bench` measured it
  costs nothing on the boot.
- **Internal RAM is tight**: the 150KB frame buffer, the machine and the
  render copy did not fit beside IRAM until the render copy's video memory
  moved to the PSRAM and the emulator's stack to 8KB. The panel is cleared at
  startup from the frame buffer, not a buffer of its own: a static one for
  that alone held 25KB for good. The report's `system` group has the
  internal heap, 73KB free with the speaker's buffers and the SD card's, and
  stack left.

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
- **The fonts are 4x9**, `shared/fonts/font_4x9.c`, generated from
  `shared/fonts/font_4x10.c` by `shared/fonts/generate-fonts.ts`, which says
  how; run it again after a change there. ymini is the default, the most
  legible on the panel (#215); atari800 and miniwi worked at 4x8 and 4x9 too.
- **The panel turns off after `display_timeout` seconds with no key** (120
  without a setting, 0 to stay on), against burn-in from a static DOS screen,
  as a PicoCalc's `display_timeout` does: asleep, its backlight off. Nothing
  is handed to the display while it is off; what changes waits in the live
  state and the first frame after draws it. A key wakes it, from the keyboard
  or a host alike, and its press is swallowed with its repeats and release, so
  waking never types into a screen nobody could see; a key held from before
  still comes up in the guest. The report's `display` group has `on`,
  `timeout_s`, `font` and `blanks`.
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

## The speaker

- **The PC speaker plays on the MAX98357A amplifier over I2S**
  (`main/speaker.c`). The core reports a square wave's frequency or 0, as on
  the PicoCalc, but here the amplifier takes samples, so a task on the first
  core keeps its DMA buffers filled at 22,050Hz: the wave by a phase
  accumulator, or silence. The DMA ring is three buffers of 128 frames, so a
  change is heard within about 17ms; the driver's default, six of 240, was
  65ms. **Above half the sample rate, 11,025Hz, a tone plays as silence**: it
  would fold back to an audible one, a 20kHz tone - which programs use for
  silence - to a loud 2kHz.
- **The same sample goes to both channels**: the amplifier plays their
  average, so a sample in one alone would play at half the level.
- **The volume is 0 to 100 (`volume` in `yax86/yax86.cfg`, default 50)**,
  mapped with a quadratic curve (`kMaxAmplitude * volume^2 / 100^2`,
  `kMaxAmplitude = 12,000` of 32,767), so 50% gives 3,000 — what sounded right
  on the device with the amplifier's fixed 9dB gain — and 0 mutes. Moving
  through presets (`Mute`, `25%`, `50%`, `75%`, `100%`) plays a short 880Hz
  preview beep at the previewed level without affecting guest tone stats;
  backing out or closing the menu restores the previous volume. Guest audio is
  silenced while the in-VM menu is open.
- The report's `speaker` group has `volume`, the tone asked for, the tone
  played and the number of changes - the POST beep is two, and `ECHO` with a
  Ctrl+G two more - which is how a test checks it without listening.

## The SD card

- **It shares the LCD's SPI bus**, chip select 39, through ESP-IDF's SD SPI
  driver (`main/sdcard.c`), which takes the bus for each of its transactions,
  so the card and the LCD's DMA take turns. Up at 400kHz, then 20MHz. The
  radio's chip select is held high so it stays off the bus.
- **There is no card detect**, so a card is looked for once, at startup, and
  checked at the block level: its size and sector 0's `55 AA`. Then, once the
  emulator has started, a 1MB read is timed while the boot redraws the
  screen. A 16GB SDHC card read it in 0.81 seconds, about 1.3MB/s, while the
  display drew 21 frames; on an idle bus, 0.63 seconds. The report's `sdcard`
  group has it all.
- **FatFs R0.16 mounts the card at startup**: `main/diskio.c` wires FatFs onto
  `main/sdcard.c` with the repository's `resources/FatFs/ff16.zip` and
  `shared/fatfs/ffconf.h` (matching `pico/picocalc`), and `SdcardStart()`
  mounts the volume and counts its root entries through `shared/fs/fs_fatfs.h`.
  The `sdcard` report group includes `fatfs` and `root_entries`. FatFs is built
  with `FF_FS_REENTRANT 0` and neither FatFs nor `sdmmc_card_t` is thread-safe,
  so card access has a single owner at all times: startup (`app_main`) performs
  all startup FatFs calls (`SdcardStart`, `SettingsRead`, `VMListFatFsRead`,
  `VMConfigFatFsRead`, and `OpenDrives` inside `EmulatorStart`) strictly before
  spawning `EmulatorTask`. When a VM boots from the card, `EmulatorTask` takes
  sole ownership of the card and `SdcardRunReadTest()` is skipped; when no VM
  boots, `app_main` marks the read test active (`SdcardBeginReadTest()`) before
  spawning `EmulatorTask` and runs `SdcardRunReadTest()`, and any menu card
  access calls `SdcardWaitReadTest()` first so FatFs and `sdmmc_card_t` remain
  single-owner at all times.
- **Settings are read from and saved to `yax86/yax86.cfg`** (`main/settings.c`,
  wrapping `shared/settings/settings.c` and `settings_fatfs.c`, on the startup
  task):
  `boot_default` (a VM name in `yax86/vm`; cleared with `settings_problem` if
  missing so the first VM listed boots), `boot_delay` (0 to 60 seconds or
  `never`, case-insensitive, 5 without it), `font` (`ymini`, `atari800`,
  `miniwi`; any font name the T-Deck does not have is warned as
  `settings_value_ignored` and keeps the default), `display_timeout` (0 to
  3600 seconds, 120 without it, 0 to stay on), `display_brightness` (1 to 255,
  matching the PicoCalc's scale so one card works on both boards, mapped onto
  the T-Deck's 16 backlight steps via `(v + 15) / 16`), `volume` (0 to 100, 50
  without it, T-Deck-specific via `take_extra`), and `keyboard_brightness` (0
  to 255, 0 without it). Both `yax86.cfg` and
  `vm.cfg` share `shared/config/config_file.c`'s tokenizer (tabs as spaces,
  leading UTF-8 BOM stripped, case-insensitive keys, spaces/tabs around `=`,
  `#` comments after leading whitespace or after a value, `#` inside an
  unquoted word kept, and any number of pairs per line). Keys meant for other
  boards or later firmware are warned and ignored (`settings_key_ignored` /
  `vm_config_key_ignored`), unknown `video_adapter`/`speed` values warn
  (`vm_config_value_ignored`), run with their defaults, and keep the original
  line on Configure save until explicitly changed, malformed lines or invalid
  values report the first problem while still reading and applying the rest of
  the file (including `boot_default`), and a missing card or file keeps
  defaults.
- **Startup launcher, Manage VMs & Settings** (`main/launcher.c`,
  `main/settings_screen.c`, `shared/ui/launcher_menu_screen.c`,
  `shared/ui/vm_manager_screen_fatfs.c`, `shared/vm/vm_ops_fatfs.c`): runs on
  the startup task before `EmulatorStart()` hands FatFs ownership to
  `EmulatorTask`, sharing `main/status_bar.c`, `main/display_power.c`,
  `main/debug_command.c`, and the PSRAM `FileBrowser` (registered in
  `main/main.c`) with `main/emulator.c`. When the card has VMs under
  `yax86/vm`, `LauncherRun()` checks any `RTC_NOINIT_ATTR` start note left
  across `esp_restart()` by `LauncherRestart()` on in-VM `Reset` (restarts the
  VM immediately) or `Power off` (opens the launcher with that VM selected and
  no countdown). At power on with VMs on the card, the default `boot_delay` is
  **5 seconds**, so the launcher counts down before starting the default VM
  (set `boot_delay=0` in `yax86/yax86.cfg` to boot immediately, e.g. when
  measuring with a VM card, or `boot_delay=never` to wait for a key). The
  launcher lets the user pick a VM, open `Manage VMs` (create new VMs with
  blank floppy or 10MB hard disk images via `SdcardGetTransferBuffer()`'s 4KB
  DMA-capable internal SRAM buffer, configure memory/video/speed/drives, rename,
  clone with progress display, and delete with file and cross-VM-user warnings;
  `KeymapToUIKey()` maps letters and `Sym` digits/`-`/`_` to `kUIKeyChar`),
  open `USB mass storage` (`shared/ui/usb_storage_screen_fatfs.c`,
  `main/usb_storage.c`, `main/usb_descriptors.c`, TinyUSB fetched at build
  time in `main/CMakeLists.txt`: switches the ESP32-S3's internal USB PHY on
  demand from USB Serial/JTAG to USB OTG composite CDC + MSC via ESP-IDF's
  private `esp_private/usb_phy.h` header — check on IDF upgrades — in DWC2 slave
  mode with PSRAM endpoint buffers bounced through `sdcard.c`'s dedicated 4KB
  DMA buffer, keeping the debug console reachable via CDC while exporting either
  the whole unmounted SD card or a single disk image, and handing the PHY back
  to USB Serial/JTAG on disconnect before remounting FatFs and reloading
  settings/VMs), or
  open `Settings` (`Display brightness`, `Volume`, `Keyboard backlight`, 4x9
  `Font`, shared `Display timeout`, and shared `Boot delay`, persisting changes
  to `yax86/yax86.cfg`). On a mounted card with no VMs yet, cold power-on and
  `Reset` still boot the built-in 360KB floppy immediately, while in-VM `Power
  off` opens the launcher so a user can create their first VM, export the card
  over USB, or configure Settings on a blank SD card. Without a mounted card,
  `LauncherRun()` returns immediately to boot the built-in floppy.
- **In-VM menu** (`main/emulator_menu_screen.c`, `shared/ui/`): opened and
  closed with **Left Shift + Right Shift** (matching the PicoCalc), pausing the
  emulator while open and drawing centered 4x9 text boxes over the guest screen
  via `DisplayBeginBox()`/`DisplayEndBox()` (with the menu's key hint on the
  status row). Navigate with the trackball (or `$` + trackball for Page
  Up/Down), select with trackball click, Enter or Space, and go back or close
  with Backspace (or `$` + trackball click for Esc). Pages compose the shared
  screen components (`floppy_drive_screen_fatfs`, `browser_screen_fatfs`,
  `vm_speed_screen`, `status_screen`, `question_screen`): hardware adjustments
  first — `Display brightness`, `Volume`, and `Keyboard backlight`
  (live-previewed as you move through presets, restored on back/close, and
  persisted to `yax86/yax86.cfg` when a card is mounted) — followed by `Floppy
  disk 1` / `Floppy disk 2` (insert/swap via the shared FatFs file browser, or
  eject, persisting to `vm.cfg` through `shared/vm/floppy_session_fatfs` when
  running a VM), `Speed` (4.77MHz / Max), live `Status` (refreshing every
  second), `Send Ctrl+Alt+Del` (for the ghosting matrix), `Reset` confirmation
  (flushes open disk images and leaves a restart note before rebooting), and
  `Power off` confirmation (whenever running a VM or with a mounted SD card,
  flushes disks and returns to the startup launcher). Brief status-row notifications confirm
  floppy insert/eject and speed changes for four seconds (shown immediately
  even while the menu remains open after an eject).

## The battery

- **GPIO 4 (`BAT_ADC`) through the 2:1 divider**, sampled as in LilyGoLib's
  `src/LilyGo_T_Deck.cpp` (median of 7 calibrated samples 200us apart, using
  ESP-IDF's curve-fitting calibration, ×2, in `main/battery.c`), every ten
  seconds, on the status row as the PicoCalc shows it: five cells and the
  percentage. No smoothing is applied; wait for a logged battery run to show
  flicker before adding any.
- **The curve is LilyGoLib's `src/LilyGo_T_Deck.cpp` curve shifted down 100mV,
  with 0% kept at 3,300mV** (`4,100mV = 100%` down to `3,300mV = 0%`, #240).
  Per the T-Deck schematic, `BAT_ADC`'s 100k/100k divider taps the switched
  `BAT` net downstream of `Q5` (SI2307), `SW1` and `Q4` (SI2301, gated by
  `PWR_EN`), not the battery connector `P3` directly, so on battery power it
  sees the cell under load minus the path drop (and reads nothing unless
  peripheral power is on). The development unit read 4,092mV (99%) unplugged
  after hours of charging under full backlight at 240MHz.
- **`kDividerRatio` stays 2, not Meshtastic's 2.11**: the same line, comment
  and all ("2.0 + 10% for correction of display undervoltage"), appears in
  seven other Meshtastic variants and was not measured on a T-Deck, and a
  proportional multiplier distorts `millivolts` and inflates low-battery
  readings for a roughly fixed load drop.
- **On USB power the row shows `USB` with no percentage, above 4,400mV.** When
  `VBUS` is present it drives `Q5`'s gate high, cutting `VBAT` off from the
  system bus, and `BAT_ADC` reads `VBUS` through `D1` (1N5819): 4.75 to 4.83V
  on the development unit, or down to about 4.45V on a 4.75V USB port. The
  TP4065B charger's `CHRG` pin drives only the blue LED, so neither charge
  level nor charging state can be read on USB. 4,400mV leaves ~200mV above a
  4.2V cell's termination while staying below a low-end USB supply. The
  report's `battery` group has the reading and the lowest and highest since
  startup.
- **Still unmeasured**: the board's real shut-off voltage (an
  unplugged-to-shutdown log would replace the bottom of the curve) and an
  optional multimeter cross-check across `P3`.

## The backlights

- **The display's backlight driver takes one of 16 levels by counting
  pulses** on GPIO 42, as LilyGO's examples/UnitTest drives it: each low then
  high steps a level down, wrapping from the dimmest to the brightest, and
  held low for 3ms it turns off (`LcdSetBacklight()` in `main/lcd.c`). The
  pulses are a microsecond each way, with interrupts off for the 32us of a
  full sweep. Stepped through 16, 8 and 2 on the device: each level distinct,
  no flicker, 2 still readable.
- **The keyboard's is the controller's `0x01, level`**, 0 to 255, sent from
  the keyboard's task. It is off by default, as on the PicoCalc.
- Both go dark with the panel's timeout and come back with it; the Settings
  menu saves them to `yax86.cfg`, and the `backlight` debug command overrides
  them directly.
