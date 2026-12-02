// The board's USB serial port, for run.ts and debug.ts.
//
// The port must be opened exactly once. The firmware waits for DTR before it
// prints anything and every open asserts it, so configuring the line with a
// separate stty first starts the run, and the first lines are gone before a
// reader attaches. That is why the line is configured through a tty.ReadStream
// wrapped around the descriptor this already holds, rather than by shelling
// out to something that would open the device again.

import {execFile, spawnSync} from 'node:child_process';
import fs from 'node:fs/promises';
import fsSync from 'node:fs';
import path from 'node:path';
import tty from 'node:tty';
import {promisify} from 'node:util';

const execFileAsync = promisify(execFile);

export type PicoChip = 'RP2040' | 'RP2350';

export interface BoardInfo {
  serial: string | null;
  chip: PicoChip;
  port: string | null;
  bootsel: boolean;
  bus: number | null;
  address: number | null;
}

export interface ListBoardsOptions {
  includeBootsel?: boolean;
  sysfsRoot?: string;
}

export interface WaitForPortOptions {
  serial?: string | null;
  timeoutMs?: number;
  list?: (options?: ListBoardsOptions) => Promise<BoardInfo[]>;
  fallbackPorts?: () => Promise<string[]>;
}

export interface PortConnection {
  write: (line: string) => Promise<void>;
  close: () => void;
}

interface ProductInfo {
  chip: PicoChip;
  bootsel: boolean;
}

interface ParsedIoregDevice {
  vid: number | null;
  pid: number | null;
  serial: string | null;
  port: string | null;
}

// How long to wait for a serial port to appear, and how long to let it settle
// once it has. Enumeration creates the node slightly before it is usable.
const kPortWaitMs = 25000;
const kPortSettleMs = 800;
const kPortPollMs = 200;
// How long to keep retrying a write the port has no room for yet, and how
// long to wait between tries.
const kWriteTimeoutMs = 2000;
const kWriteRetryMs = 5;
// Environment variable naming the target board's USB serial when --serial is
// not passed on the command line.
export const kSerialEnv = 'YAX86_PICO_SERIAL';

// Raspberry Pi USB vendor ID and the product IDs used by RP2040 and RP2350
// boards in CDC (pico_stdio_usb / yax86_picocalc) and BOOTSEL modes.
const kVendorRaspberryPi = 0x2e8a;
const kProductRP2040Bootsel = 0x0003;
const kProductRP2350CDC = 0x0009;
const kProductRP2040CDC = 0x000a;
const kProductRP2350Bootsel = 0x000f;
const kProductInfo: Record<number, ProductInfo> = {
  [kProductRP2040Bootsel]: {chip: 'RP2040', bootsel: true},
  [kProductRP2350CDC]: {chip: 'RP2350', bootsel: false},
  [kProductRP2040CDC]: {chip: 'RP2040', bootsel: false},
  [kProductRP2350Bootsel]: {chip: 'RP2350', bootsel: true},
};

// What a CDC port's node in /dev is named: ttyACM0 on Linux, and
// cu.usbmodem<location> on macOS. macOS gives each port two nodes, and the
// tty.usbmodem one waits in open() for carrier detect, where the cu one does
// not.
const kPortPrefix =
  process.platform === 'darwin' ? 'cu.usbmodem' : 'ttyACM';
// The ports looked for, as a person would write them, for messages.
export const kPortPattern = `/dev/${kPortPrefix}*`;
// Generous output cap for `ioreg` on macOS, whose USB registry dump can exceed
// Node's default 1MB buffer on a busy hub tree.
const kIoregMaxBuffer = 16 * 1024 * 1024;

export const delay = (ms: number): Promise<void> =>
  new Promise((resolve) => setTimeout(resolve, ms));

// Resolve the target board's serial from a --serial flag, falling back to
// YAX86_PICO_SERIAL. An explicit empty flag clears the environment variable.
export function resolveSerial(flag: string | undefined): string | null {
  const value = flag !== undefined ? flag : process.env[kSerialEnv];
  return value ? value : null;
}

function sortBoards(boards: BoardInfo[]): BoardInfo[] {
  return [...boards].sort((a, b) => {
    const sa = a.serial ?? '';
    const sb = b.serial ?? '';
    if (sa !== sb) {
      return sa < sb ? -1 : 1;
    }
    const pa = a.port ?? '';
    const pb = b.port ?? '';
    return pa < pb ? -1 : pa > pb ? 1 : 0;
  });
}

async function readTrimmed(filePath: string): Promise<string | null> {
  try {
    return (await fs.readFile(filePath, 'utf8')).trim();
  } catch {
    return null;
  }
}

// Find the /dev/ttyACM* node belonging to a Linux USB device under sysfs.
async function findLinuxTtyPort(
  devDir: string,
  devName: string,
): Promise<string | null> {
  let entries: string[];
  try {
    entries = await fs.readdir(devDir);
  } catch {
    return null;
  }
  const prefix = `${devName}:`;
  for (const entry of entries) {
    if (!entry.startsWith(prefix)) {
      continue;
    }
    let ttys: string[];
    try {
      ttys = await fs.readdir(path.join(devDir, entry, 'tty'));
    } catch {
      continue;
    }
    for (const ttyName of ttys.sort()) {
      if (!ttyName.startsWith('ttyACM')) {
        continue;
      }
      const port = path.join('/dev', ttyName);
      try {
        await fs.access(port);
        return port;
      } catch {
        continue;
      }
    }
  }
  return null;
}

// Discover connected Pico boards on Linux by reading USB descriptors and
// attached ttyACM nodes from sysfs.
async function listBoardsLinux({
  includeBootsel = false,
  sysfsRoot = '/sys/bus/usb/devices',
}: ListBoardsOptions = {}): Promise<BoardInfo[]> {
  let entries: string[];
  try {
    entries = await fs.readdir(sysfsRoot);
  } catch {
    return [];
  }
  const boards: BoardInfo[] = [];
  for (const entry of entries) {
    // USB interface directories carry ":<config>.<iface>"; skip them.
    if (entry.includes(':')) {
      continue;
    }
    const devDir = path.join(sysfsRoot, entry);
    const vidText = await readTrimmed(path.join(devDir, 'idVendor'));
    const pidText = await readTrimmed(path.join(devDir, 'idProduct'));
    if (vidText === null || pidText === null) {
      continue;
    }
    const vid = parseInt(vidText, 16);
    const pid = parseInt(pidText, 16);
    if (vid !== kVendorRaspberryPi) {
      continue;
    }
    const info = kProductInfo[pid];
    if (info === undefined) {
      continue;
    }
    if (info.bootsel) {
      if (!includeBootsel) {
        continue;
      }
      // In BOOTSEL mode an RP2040 exposes a fixed bootrom USB serial rather
      // than its flash unique ID; populateBootselSerials() asks picotool for
      // the real ID when it is needed.
      const serial =
        pid === kProductRP2040Bootsel
          ? null
          : await readTrimmed(path.join(devDir, 'serial'));
      const busText = await readTrimmed(path.join(devDir, 'busnum'));
      const addrText = await readTrimmed(path.join(devDir, 'devnum'));
      boards.push({
        serial,
        chip: info.chip,
        port: null,
        bootsel: true,
        bus: busText !== null ? Number(busText) : null,
        address: addrText !== null ? Number(addrText) : null,
      });
      continue;
    }
    const port = await findLinuxTtyPort(devDir, entry);
    if (port === null && !includeBootsel) {
      continue;
    }
    const serial = await readTrimmed(path.join(devDir, 'serial'));
    boards.push({
      serial,
      chip: info.chip,
      port,
      bootsel: false,
      bus: null,
      address: null,
    });
  }
  return sortBoards(boards);
}

// Parse `ioreg -r -c IOUSBHostDevice -l -w0` output into Pico board records.
// Each IOUSBHostDevice appears as a top-level `+-o` block; nested
// IOUSBHostDevice subtrees (under USB hubs) are skipped so a hub never claims
// a child board's serial or callout device.
export function parseIoregUSBDevices(
  text: string,
  includeBootsel = false,
): BoardInfo[] {
  const devices: ParsedIoregDevice[] = [];
  let current: ParsedIoregDevice | null = null;
  let skipIndent: number | null = null;
  for (const line of text.split('\n')) {
    if (line.startsWith('+-o ')) {
      if (current !== null) {
        devices.push(current);
      }
      current = {vid: null, pid: null, serial: null, port: null};
      skipIndent = null;
      continue;
    }
    if (current === null) {
      continue;
    }
    const nodeMatch = line.match(/^([ |\\]*)\+-o /);
    if (nodeMatch !== null) {
      const indent = nodeMatch[1].length;
      if (skipIndent !== null && indent <= skipIndent) {
        skipIndent = null;
      }
      if (skipIndent === null && line.includes('<class IOUSBHostDevice')) {
        skipIndent = indent;
      }
      continue;
    }
    if (skipIndent !== null) {
      continue;
    }
    if (current.vid === null) {
      const match = line.match(/"idVendor"\s*=\s*(0x[0-9a-fA-F]+|\d+)/);
      if (match !== null) {
        current.vid = Number(match[1]);
        continue;
      }
    }
    if (current.pid === null) {
      const match = line.match(/"idProduct"\s*=\s*(0x[0-9a-fA-F]+|\d+)/);
      if (match !== null) {
        current.pid = Number(match[1]);
        continue;
      }
    }
    if (current.serial === null) {
      const match = line.match(
        /"(?:USB Serial Number|kUSBSerialNumberString)"\s*=\s*"([^"]*)"/,
      );
      if (match !== null) {
        current.serial = match[1] || null;
        continue;
      }
    }
    if (current.port === null) {
      const match = line.match(/"IOCalloutDevice"\s*=\s*"([^"]*)"/);
      if (match !== null) {
        current.port = match[1] || null;
      }
    }
  }
  if (current !== null) {
    devices.push(current);
  }
  const boards: BoardInfo[] = [];
  for (const dev of devices) {
    if (dev.vid !== kVendorRaspberryPi || dev.pid === null) {
      continue;
    }
    const info = kProductInfo[dev.pid];
    if (info === undefined) {
      continue;
    }
    if (info.bootsel) {
      if (!includeBootsel) {
        continue;
      }
      boards.push({
        serial: dev.pid === kProductRP2040Bootsel ? null : dev.serial,
        chip: info.chip,
        port: null,
        bootsel: true,
        bus: null,
        address: null,
      });
      continue;
    }
    if (dev.port === null && !includeBootsel) {
      continue;
    }
    boards.push({
      serial: dev.serial,
      chip: info.chip,
      port: dev.port,
      bootsel: false,
      bus: null,
      address: null,
    });
  }
  return sortBoards(boards);
}

// Discover connected Pico boards on macOS from the I/O Registry.
async function listBoardsDarwin({
  includeBootsel = false,
}: ListBoardsOptions = {}): Promise<BoardInfo[]> {
  try {
    const {stdout} = await execFileAsync(
      'ioreg',
      ['-r', '-c', 'IOUSBHostDevice', '-l', '-w0'],
      {maxBuffer: kIoregMaxBuffer},
    );
    return parseIoregUSBDevices(stdout, includeBootsel);
  } catch {
    return [];
  }
}

export async function listBoards(
  options: ListBoardsOptions = {},
): Promise<BoardInfo[]> {
  if (process.platform === 'darwin') {
    return listBoardsDarwin(options);
  }
  return listBoardsLinux(options);
}

// Query picotool for the flash unique ID of any RP2040 currently in BOOTSEL
// mode, since its bootrom does not expose the flash ID over USB.
export function populateBootselSerials(boards: BoardInfo[]): BoardInfo[] {
  if (!boards.some((board) => board.bootsel && board.serial === null)) {
    return boards;
  }
  const totalBootsel = boards.filter((board) => board.bootsel).length;
  return sortBoards(
    boards.map((board) => {
      if (!board.bootsel || board.serial !== null) {
        return board;
      }
      const args = ['info', '-d'];
      if (board.bus !== null && board.address !== null) {
        args.push('--bus', String(board.bus), '--address', String(board.address));
      } else if (totalBootsel > 1) {
        return board;
      }
      const result = spawnSync('picotool', args, {encoding: 'utf8'});
      if (result.status !== 0 || !result.stdout) {
        return board;
      }
      const match = result.stdout.match(/flash id:\s*0x([0-9a-fA-F]+)/i);
      if (match === null) {
        return board;
      }
      return {...board, serial: match[1].toUpperCase()};
    }),
  );
}

function formatBoardList(boards: BoardInfo[]): string {
  const rows: [string, PicoChip, string][] = boards.map((board) => [
    board.serial ?? '(unknown serial)',
    board.chip,
    board.port ?? (board.bootsel ? 'BOOTSEL' : '(enumerating)'),
  ]);
  const serialWidth = Math.max(...rows.map(([s]) => s.length));
  const chipWidth = Math.max(...rows.map(([, c]) => c.length));
  return rows
    .map(
      ([s, c, loc]) =>
        `  ${s.padEnd(serialWidth)}  ${c.padEnd(chipWidth)}  ${loc}`,
    )
    .join('\n');
}

export function formatMultipleBoardsError(boards: BoardInfo[]): string {
  return (
    'multiple Pico boards connected:\n' +
    formatBoardList(boards) +
    `\nPass --serial <serial> or set ${kSerialEnv} to choose one.`
  );
}

export function formatNoPortError(
  serial: string | null,
  boards: BoardInfo[] = [],
): string {
  if (serial === null) {
    return `no ${kPortPattern} appeared`;
  }
  let message = `no Pico with serial ${serial} appeared`;
  if (boards.length > 0) {
    message += `\nConnected boards:\n${formatBoardList(boards)}`;
  }
  return message;
}

// Fallback scan of /dev for CDC nodes when USB metadata discovery finds
// nothing (for instance, on an untested macOS ioreg layout).
async function listDevPorts(): Promise<string[]> {
  try {
    return (await fs.readdir('/dev'))
      .filter((name) => name.startsWith(kPortPrefix))
      .sort()
      .map((name) => path.join('/dev', name));
  } catch {
    return [];
  }
}

// Find a board's CDC port. Not hard-coded: the port re-enumerates after
// every flash and after a watchdog reset, and can come back on a different
// node than it left on.
//
// With serial given, waits for the board with that USB serial number (case-
// insensitive). Without one, refuses if more than one Pico is connected,
// listing each board's serial number and chip so the caller can choose one.
// If discovery finds nothing and no serial was requested, falls back to a
// single /dev/ttyACM* or /dev/cu.usbmodem* node so single-board use keeps
// working even if USB metadata parsing fails.
export async function waitForPort({
  serial = null,
  timeoutMs = kPortWaitMs,
  list = listBoards,
  fallbackPorts = listDevPorts,
}: WaitForPortOptions = {}): Promise<string | null> {
  const target = serial ? serial.toUpperCase() : null;
  const end = Date.now() + timeoutMs;
  let first = true;
  while (Date.now() < end) {
    if (target !== null) {
      const boards = await list({includeBootsel: false});
      const match = boards.find(
        (board) =>
          board.serial !== null && board.serial.toUpperCase() === target,
      );
      if (match !== undefined && match.port !== null) {
        // A port that was already there has settled long since; one that has
        // just appeared, after a flash or a reset, is given time to.
        if (!first) {
          await delay(kPortSettleMs);
        }
        return match.port;
      }
    } else {
      const boards = await list({includeBootsel: true});
      if (boards.length > 1) {
        throw new Error(
          formatMultipleBoardsError(populateBootselSerials(boards)),
        );
      }
      if (boards.length === 1) {
        if (boards[0].port !== null) {
          if (!first) {
            await delay(kPortSettleMs);
          }
          return boards[0].port;
        }
      } else {
        const ports = await fallbackPorts();
        if (ports.length === 1) {
          if (!first) {
            await delay(kPortSettleMs);
          }
          return ports[0];
        }
      }
    }
    first = false;
    await delay(kPortPollMs);
  }
  return null;
}

function isErrnoException(e: unknown): e is NodeJS.ErrnoException {
  return typeof e === 'object' && e !== null && 'code' in e;
}

// Open the port, in raw mode: no echo, no line discipline, and no translation
// in either direction. The baud rate is ignored by a CDC port.
//
// onLine is called with each line as it arrives, its CRLF made LF - the SDK's
// stdio ends every line with CRLF - and onClose once the port goes. Returns
// a function that writes a line to the board, resolving once it is all
// written, and one that closes the port.
export function openPort(
  port: string,
  onLine: (line: string) => void,
  onClose: () => void = () => {},
): PortConnection {
  const fd = fsSync.openSync(
    port,
    fsSync.constants.O_RDWR | fsSync.constants.O_NOCTTY,
  );
  let stream: tty.ReadStream;
  try {
    stream = new tty.ReadStream(fd);
  } catch (e) {
    fsSync.closeSync(fd);
    throw e;
  }
  stream.setRawMode(true);
  // The part of a line that has arrived without its end yet.
  let pending = '';
  stream.on('data', (chunk: Buffer) => {
    const lines = (pending + chunk.toString('latin1')).split('\n');
    pending = lines.pop() ?? '';
    for (const line of lines) {
      onLine(line.endsWith('\r') ? line.slice(0, -1) : line);
    }
  });
  stream.on('error', () => onClose());
  stream.on('close', () => onClose());
  // The stream puts the descriptor in non-blocking mode, so a write the port
  // has no room for fails with EAGAIN rather than waiting, and is tried again.
  //
  // A line is sent with a newline before it as well as after, so that it
  // starts a line of its own on the board whatever came before it. The port
  // opens with echo on, as a tty does, until it is made raw: what the board
  // says while it is open that way - to this, or to anything else that opens
  // it, such as stty - is echoed back, and lands in the board's command line
  // without the end of the line. The next command would be read as the rest
  // of that line and lost. The board ignores an empty line, and answers the
  // echo with an error under id 0, which nothing waits for.
  const write = async (line: string): Promise<void> => {
    let data = Buffer.from('\n' + line + '\n', 'latin1');
    const end = Date.now() + kWriteTimeoutMs;
    while (data.length > 0) {
      try {
        data = data.subarray(fsSync.writeSync(fd, data));
      } catch (e: unknown) {
        if (!isErrnoException(e) || e.code !== 'EAGAIN' || Date.now() > end) {
          throw e;
        }
        await delay(kWriteRetryMs);
      }
    }
  };
  return {write, close: () => stream.destroy()};
}
