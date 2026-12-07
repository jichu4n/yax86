// ESP32-S3 boards on USB, for esp32/bench/run.ts, esp32/tdeck/flash.ts and
// tools/debug.ts: finding an S3 by its USB Serial/JTAG, which it has in the
// ROM's bootloader and in the app alike, and flashing a build with ESP-IDF's
// esptool. Opening the port is shared/serial.ts's openPort(), which does not
// reset the chip (esp32/bench/AGENTS.md).

import {execFile, spawnSync} from 'node:child_process';
import fs from 'node:fs/promises';
import fsSync from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {promisify} from 'node:util';
import {delay} from '../../shared/serial.ts';

const execFileAsync = promisify(execFile);

// The environment variable naming the board's USB serial number, its MAC,
// when more than one S3 is attached.
export const kSerialEnv = 'YAX86_ESP32_SERIAL';

// An S3 attached: its USB serial number, the chip's MAC, and its serial port.
export interface Esp32Board {
  serial: string | null;
  port: string | null;
}

// The S3's USB Serial/JTAG (in the ROM bootloader and normal runtime) and the
// T-Deck's USB OTG composite CDC+MSC mode (active during USB mass storage).
const kVendorEspressif = 0x303a;
const kProductUSBSerialJTAG = 0x1001;
const kProductUSBStorageCDC = 0x4005;
// How long to wait for the port to appear after a flash or a reset, how
// often to look, and how long to let it settle once it has.
const kPortWaitMs = 20000;
const kPortPollMs = 200;
const kPortSettleMs = 1000;
const kFlashBaud = '921600';
const kIoregMaxBuffer = 16 * 1024 * 1024;

// The S3s attached, each {serial, port}: from the I/O Registry on macOS and
// /dev/serial/by-id on Linux. The USB serial number is the chip's MAC.
export async function listBoards(): Promise<Esp32Board[]> {
  if (process.platform === 'darwin') {
    let stdout: string;
    try {
      ({stdout} = await execFileAsync(
        'ioreg',
        ['-r', '-c', 'IOUSBHostDevice', '-l', '-w0'],
        {maxBuffer: kIoregMaxBuffer},
      ));
    } catch {
      return [];
    }
    // A device behind a hub is nested in the hub's subtree rather than listed
    // as a root, so each device's subtree is cut out by indentation: from its
    // node to the next node no deeper than it. Its own properties come before
    // its children's, and its serial port's node is among the children.
    const lines = stdout.split('\n');
    const nodeIndent = (line: string): number | null => {
      const m = line.match(/^([ |]*)\+-o /);
      return m === null ? null : m[1].length;
    };
    const boards: Esp32Board[] = [];
    for (let i = 0; i < lines.length; ++i) {
      const indent = nodeIndent(lines[i]);
      if (indent === null || !lines[i].includes('<class IOUSBHostDevice')) {
        continue;
      }
      let end = i + 1;
      while (end < lines.length) {
        const next = nodeIndent(lines[end]);
        if (next !== null && next <= indent) {
          break;
        }
        ++end;
      }
      const block = lines.slice(i + 1, end).join('\n');
      const find = (re: RegExp): string | null => {
        const m = block.match(re);
        return m === null ? null : m[1];
      };
      const vid = Number(find(/"idVendor"\s*=\s*(0x[0-9a-fA-F]+|\d+)/));
      const pid = Number(find(/"idProduct"\s*=\s*(0x[0-9a-fA-F]+|\d+)/));
      if (
        vid !== kVendorEspressif ||
        (pid !== kProductUSBSerialJTAG && pid !== kProductUSBStorageCDC)
      ) {
        continue;
      }
      boards.push({
        serial: find(/"(?:USB Serial Number|kUSBSerialNumberString)"\s*=\s*"([^"]*)"/),
        port: find(/"IOCalloutDevice"\s*=\s*"([^"]*)"/),
      });
    }
    return boards;
  }
  const dir = '/dev/serial/by-id';
  let names: string[];
  try {
    names = await fs.readdir(dir);
  } catch {
    return [];
  }
  const boards: Esp32Board[] = [];
  for (const name of names) {
    if (
      !name.startsWith('usb-Espressif_USB_JTAG') &&
      !name.startsWith('usb-yax86_T-Deck_')
    ) {
      continue;
    }
    // A board re-enumerating after a flash or reset can go between the
    // listing and this, which is no board yet rather than an error.
    let port: string;
    try {
      port = fsSync.realpathSync(path.join(dir, name));
    } catch {
      continue;
    }
    boards.push({
      serial: name.match(/_([0-9A-F:]+)-if\d+$/i)?.[1] ?? null,
      port,
    });
  }
  return boards;
}

// The port of the one board attached, or of the one whose serial is given.
export async function waitForPort(serial: string | null): Promise<string> {
  const end = Date.now() + kPortWaitMs;
  let first = true;
  while (Date.now() < end) {
    const boards = (await listBoards()).filter(
      (board): board is Esp32Board & {port: string} =>
        board.port !== null &&
        (serial === null ||
          (board.serial ?? '').toUpperCase() === serial.toUpperCase()),
    );
    if (boards.length > 1) {
      throw new Error(
        'More than one ESP32-S3 is attached; choose one with --serial:\n' +
          boards.map((b) => `  ${b.serial}  ${b.port}`).join('\n'),
      );
    }
    if (boards.length === 1) {
      if (!first) {
        await delay(kPortSettleMs);
      }
      return boards[0].port;
    }
    first = false;
    await delay(kPortPollMs);
  }
  throw new Error(
    serial === null
      ? 'No ESP32-S3 found on USB. Is it plugged in and powered on?'
      : `No ESP32-S3 with serial ${serial} found on USB.`,
  );
}

// ESP-IDF's Python, which has esptool: the one export.sh set up, or the
// newest under ~/.espressif.
export function findPython(): string {
  if (process.env.IDF_PYTHON_ENV_PATH) {
    return path.join(process.env.IDF_PYTHON_ENV_PATH, 'bin', 'python');
  }
  const root = path.join(os.homedir(), '.espressif', 'python_env');
  let envs: string[] = [];
  try {
    envs = fsSync.readdirSync(root).filter((name) => name.startsWith('idf'));
  } catch {
    // Reported below.
  }
  if (envs.length === 0) {
    throw new Error('ESP-IDF Python not found: source ESP-IDF\'s export.sh');
  }
  envs.sort((a, b) => a.localeCompare(b, undefined, {numeric: true}));
  return path.join(root, envs[envs.length - 1], 'bin', 'python');
}

export function flash(buildDir: string, port: string): void {
  const result = spawnSync(
    findPython(),
    [
      '-m', 'esptool', '--chip', 'esp32s3', '-p', port, '-b', kFlashBaud,
      '--before', 'default-reset', '--after', 'watchdog-reset',
      'write-flash', '@flash_args',
    ],
    {cwd: buildDir, stdio: ['ignore', 'inherit', 'inherit']},
  );
  if (result.status !== 0) {
    throw new Error(`esptool failed with status ${result.status}`);
  }
}
