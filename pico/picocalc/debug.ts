#!/usr/bin/env node

// Drives the PicoCalc runtime, or the T-Deck's in esp32/tdeck, over USB
// serial: reads its screen, presses keys for the guest and asks for its
// report, through the commands in src/debug_command.c, which the T-Deck's
// answers the same way.
//
//   ./debug.ts [--board picocalc|tdeck] [--serial SERIAL] screen [--attrs]
//   ./debug.ts screenshot screen.png
//   ./debug.ts type 'DIR C:\r'
//   ./debug.ts key f6 [--state press|release]
//   ./debug.ts wait 'A>' [--timeout SECONDS]
//   ./debug.ts report
//   ./debug.ts ping
//   ./debug.ts run SCRIPT [--timeout SECONDS]
//
// The board is the one attached, a PicoCalc's Pico or a T-Deck's ESP32-S3;
// with both kinds attached, choose with --board. With more than one of a
// kind, choose one with --serial, or YAX86_PICO_SERIAL and YAX86_ESP32_SERIAL
// (a T-Deck's serial number is its MAC).
//
// The board takes a key at a time, as its keyboard sends them, so text to
// type is sent as the keys that type it, as a hand would. On a PicoCalc that
// is a character's own key, with Shift held around the ones that need it. A
// T-Deck types symbols with its Sym key, not Shift, so each character is sent
// whole and the board presses the keys that type it. It takes \r, \n,
// \t, \b, \e and \\ escapes, since a shell makes it awkward to pass the
// characters themselves. A pattern to wait for is a
// JavaScript regular expression, matched against the screen's rows joined by
// newlines, each row padded with spaces to the screen's width, and with ^ and
// $ matching at the start and end of each row.
//
// A script is the same commands a line each - "type DIR\r", "wait A>",
// "sleep 1.5" - with # for a comment, run in order in one session. A wait
// that times out stops the script and exits non-zero, which is what makes a
// script a test.
//
// A wait matches whatever is on the screen, and a key is answered once it is
// queued, not once the guest has it, so a wait straight after typing can see
// the screen from before. Wait for something only the new input can produce:
// after "type CLS\r", the prompt alone on a blank screen -
// "wait ^A> *\n(?![\s\S]*\S)" - rather than any prompt.
//
// A screenshot is the whole panel - the guest's screen and the status lines
// below it - written as a PNG: on a PicoCalc read back from the panel, 320x320;
// on a T-Deck, whose panel cannot be read back, its frame buffer, 320x240.
//
// The port is opened once for the whole session, for the reason in
// ../bench/serial.ts. Lines the board sends unasked - its logs - are shown as
// they come.

import fs from 'node:fs/promises';
import {parseArgs} from 'node:util';
import zlib from 'node:zlib';
import {
  parseLine,
  formatLine,
  formatValue,
  toNumber,
} from '../bench/logfmt.ts';
import type {LogfmtRecord} from '../bench/logfmt.ts';
import {
  delay,
  resolveSerial,
  listBoards,
  populateBootselSerials,
  formatNoPortError,
  waitForPort,
  openPort,
} from '../bench/serial.ts';
import type {PortConnection} from '../bench/serial.ts';
import * as esp32 from '../../esp32/common/serial.ts';

// The kinds of board this drives, which type text differently.
type BoardKind = 'picocalc' | 'tdeck';

// Code page 437, which the guest's text is in, as Unicode.
const kCP437 =
  ' ☺☻♥♦♣♠•◘○◙♂♀♪♫☼►◄↕‼¶§▬↨↑↓→←∟↔▲▼' +
  ' !"#$%&\'()*+,-./0123456789:;<=>?' +
  '@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_' +
  '`abcdefghijklmnopqrstuvwxyz{|}~⌂' +
  'ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜ¢£¥₧ƒ' +
  'áíóúñÑªº¿⌐¬½¼¡«»░▒▓│┤╡╢╖╕╣║╗╝╜╛┐' +
  '└┴┬├─┼╞╟╚╔╩╦╠═╬╧╨╤╥╙╘╒╓╫╪┘┌█▄▌▐▀' +
  'αßΓπΣσµτΦΘΩδ∞φε∩≡±≥≤⌠⌡÷≈°∙·√ⁿ²■\u00A0';
if ([...kCP437].length !== 256) {
  throw new Error('the code page 437 table is not 256 characters');
}
const kCP437Characters = [...kCP437];

// How long to wait before sending again a key the board had no room for.
const kKeyRetryMs = 50;
// The keys for the characters text can have that are not printable, and for
// the space, which a key name cannot be.
const kTextKeyNames: Record<string, string> = {
  '\r': 'enter',
  '\n': 'enter',
  '\t': 'tab',
  '\b': 'backspace',
  '\x1b': 'esc',
  ' ': 'space',
};
// The characters typed with Shift held, other than the capital letters.
const kShiftedSymbols = '~!@#$%^&*()_+{}|:"<>?';

// How long a command may take to be answered, and how often a wait looks at
// the screen.
const kReplyTimeoutMs = 5000;
const kWaitPollMs = 250;
const kDefaultWaitSeconds = 30;
// Reading the panel back and sending it takes about two seconds.
const kScreenshotTimeoutMs = 30000;

interface PendingRequest {
  lines: LogfmtRecord[];
  timer: ReturnType<typeof setTimeout>;
  resolve: (lines: LogfmtRecord[]) => void;
}

interface ScreenData {
  header: LogfmtRecord;
  text: string[];
  attributes: string[];
}

interface StepOptions {
  attrs?: boolean;
  state?: string;
  timeout?: string;
}

// Undo the escapes text to type is given with.
function unescape(text: string): string {
  return text.replace(/\\(.)/g, (_match, code: string) => {
    switch (code) {
      case 'r':
        return '\r';
      case 'n':
        return '\n';
      case 't':
        return '\t';
      case 'b':
        return '\b';
      case 'e':
        return '\x1b';
      default:
        return code;
    }
  });
}

// An image as a PNG: 8-bit RGB, from rows of RGB triples.
function encodePNG(width: number, height: number, rgb: Buffer): Buffer {
  const chunk = (type: string, data: Buffer): Buffer => {
    const length = Buffer.alloc(4);
    length.writeUInt32BE(data.length);
    const body = Buffer.concat([Buffer.from(type, 'latin1'), data]);
    const crc = Buffer.alloc(4);
    crc.writeUInt32BE(zlib.crc32(body));
    return Buffer.concat([length, body, crc]);
  };
  const header = Buffer.alloc(13);
  header.writeUInt32BE(width, 0);
  header.writeUInt32BE(height, 4);
  // 8 bits a channel, truecolor, and the standard compression, filter and
  // (no) interlace methods.
  header.set([8, 2, 0, 0, 0], 8);
  // Each row is led by its filter type, 0 for none.
  const stride = width * 3;
  const raw = Buffer.alloc((stride + 1) * height);
  for (let y = 0; y < height; ++y) {
    rgb.copy(raw, y * (stride + 1) + 1, y * stride, (y + 1) * stride);
  }
  return Buffer.concat([
    Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]),
    chunk('IHDR', header),
    chunk('IDAT', zlib.deflateSync(raw)),
    chunk('IEND', Buffer.alloc(0)),
  ]);
}

// A connection to the board: sends commands and collects their replies.
class Board {
  kind: BoardKind;
  nextId: number;
  waiting: Map<string, PendingRequest>;
  connection: PortConnection;

  constructor(port: string, quiet: boolean, kind: BoardKind) {
    this.kind = kind;
    this.nextId = 1;
    this.waiting = new Map();
    this.connection = openPort(port, (line) => this.onLine(line, quiet));
  }

  onLine(line: string, quiet: boolean): void {
    const record = parseLine(line);
    if (record !== null && record.kind === 'reply' && record.id !== undefined) {
      const request = this.waiting.get(record.id);
      if (request !== undefined) {
        request.lines.push(record);
        if (record.status !== undefined) {
          this.waiting.delete(record.id);
          clearTimeout(request.timer);
          request.resolve(request.lines);
        }
        return;
      }
    }
    if (!quiet) {
      process.stderr.write(line + '\n');
    }
  }

  // Send a command and resolve with its reply's lines, the last of which has
  // its status. Rejects if the status is not ok, or if no reply comes.
  command(
    name: string,
    args: Record<string, string> = {},
    timeoutMs = kReplyTimeoutMs,
  ): Promise<LogfmtRecord[]> {
    const id = String(this.nextId++);
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.waiting.delete(id);
        reject(new Error(`no reply to ${name}`));
      }, timeoutMs);
      this.waiting.set(id, {
        lines: [],
        timer,
        resolve: (lines) => {
          const last = lines[lines.length - 1];
          if (last.status !== 'ok') {
            reject(new Error(`${name}: ${last.error ?? last.status}`));
          } else {
            resolve(lines);
          }
        },
      });
      this.connection.write(formatLine({id, cmd: name, ...args})).catch((e) => {
        clearTimeout(timer);
        this.waiting.delete(id);
        reject(e);
      });
    });
  }

  // The screen, as the guest shows it: a row a line, in Unicode.
  async screen(withAttributes = false): Promise<ScreenData> {
    const lines = await this.command(
      'screen',
      withAttributes ? {attrs: 'true'} : {},
    );
    const header = lines[0];
    const rows: Buffer[] = [];
    const attributes: string[] = [];
    for (const line of lines) {
      const row = toNumber(line.row);
      if (row === undefined) {
        continue;
      }
      if (line.chars !== undefined) {
        rows[row] = Buffer.from(line.chars, 'hex');
      } else if (line.attrs !== undefined) {
        attributes[row] = line.attrs;
      }
    }
    return {
      header,
      text: rows.map((bytes) =>
        [...bytes].map((b) => kCP437Characters[b]).join(''),
      ),
      attributes,
    };
  }

  // The panel, as a PNG.
  async screenshot(): Promise<Buffer> {
    const lines = await this.command('screenshot', {}, kScreenshotTimeoutMs);
    const width = toNumber(lines[0].width);
    const height = toNumber(lines[0].height);
    if (width === undefined || height === undefined) {
      throw new Error('screenshot: missing dimensions');
    }
    const rgb = Buffer.alloc(width * height * 3);
    // Runs of one color: RGB565, then how many pixels less one.
    let offset = 0;
    for (const line of lines) {
      if (line.runs === undefined) {
        continue;
      }
      const runs = Buffer.from(line.runs, 'hex');
      for (let i = 0; i + 2 < runs.length; i += 3) {
        // Each channel widened to 8 bits by repeating its top bits.
        const pixel = runs.readUInt16BE(i);
        const r = pixel >> 11;
        const g = (pixel >> 5) & 0x3f;
        const b = pixel & 0x1f;
        for (let n = runs[i + 2]; n >= 0 && offset < rgb.length; --n) {
          rgb[offset++] = (r << 3) | (r >> 2);
          rgb[offset++] = (g << 2) | (g >> 4);
          rgb[offset++] = (b << 3) | (b >> 2);
        }
      }
    }
    if (offset !== rgb.length) {
      throw new Error(
        `screenshot: ${offset / 3} of ${width * height} pixels arrived`,
      );
    }
    return encodePNG(width, height, rgb);
  }

  // Press, release or tap a key by name. A key the board has no room for
  // is refused and not queued, so it is sent again until there is room.
  async key(name: string, state?: string): Promise<void> {
    const args: Record<string, string> =
      state === undefined ? {name} : {name, state};
    for (;;) {
      try {
        await this.command('key', args);
        return;
      } catch (e: unknown) {
        if (!(e instanceof Error) || !e.message.endsWith('queue_full')) {
          throw e;
        }
        await delay(kKeyRetryMs);
      }
    }
  }

  // Type text, as the keys that type it.
  async type(text: string): Promise<void> {
    for (const character of text) {
      const name = kTextKeyNames[character] ?? character;
      if (this.kind === 'tdeck') {
        if (name === character && (character < ' ' || character > '~')) {
          throw new Error(`cannot type ${formatValue(character)}`);
        }
        await this.key(name);
        continue;
      }
      const shifted =
        (character >= 'A' && character <= 'Z') ||
        kShiftedSymbols.includes(character);
      if (name === character && (character < ' ' || character > '~')) {
        throw new Error(`cannot type ${formatValue(character)}`);
      }
      if (shifted) {
        await this.key('shift', 'press');
      }
      await this.key(name);
      if (shifted) {
        await this.key('shift', 'release');
      }
    }
  }

  close(): void {
    this.connection.close();
  }
}

function printScreen({header, text, attributes}: ScreenData): void {
  const cursor =
    header.cursor_row !== undefined
      ? `, cursor at row ${header.cursor_row} column ${header.cursor_column}`
      : '';
  console.log(
    `mode ${header.mode}, ${header.columns}x${header.rows}${cursor}`,
  );
  const width = text.length > 0 ? text[0].length : 0;
  console.log('+' + '-'.repeat(width) + '+');
  text.forEach((row, i) => {
    console.log('|' + row + '|' + (attributes[i] ? ' ' + attributes[i] : ''));
  });
  console.log('+' + '-'.repeat(width) + '+');
}

// Carry out one step: a command and what follows it, as given on the command
// line or a line of a script. Text to type and a pattern to wait for are the
// whole of what follows, spaces and all.
async function runStep(
  board: Board,
  verb: string,
  argument: string,
  options: StepOptions,
): Promise<boolean> {
  const rest = argument.split(/\s+/).filter((word) => word.length > 0);
  switch (verb) {
    case 'screen':
      printScreen(await board.screen(options.attrs));
      return true;
    case 'screenshot': {
      if (rest.length !== 1) {
        throw new Error('screenshot needs a file to write the PNG to');
      }
      await fs.writeFile(rest[0], await board.screenshot());
      return true;
    }
    case 'type':
      await board.type(unescape(argument));
      return true;
    case 'key':
      await board.key(rest[0], rest[1] ?? options.state);
      return true;
    case 'wait': {
      const pattern = new RegExp(argument, 'm');
      const seconds = Number(options.timeout ?? kDefaultWaitSeconds);
      const end = Date.now() + seconds * 1000;
      while (Date.now() < end) {
        // A graphics mode has no text to match, which is no match yet: the
        // keys that leave it may still be on their way. Nor has the launcher,
        // before a VM starts, which is no match yet either.
        let text: string[] | null = null;
        try {
          ({text} = await board.screen());
        } catch (e: unknown) {
          if (
            !(e instanceof Error) ||
            (!e.message.endsWith('not_text_mode') &&
              !e.message.endsWith('no_guest'))
          ) {
            throw e;
          }
        }
        if (text !== null && pattern.test(text.join('\n'))) {
          return true;
        }
        await delay(kWaitPollMs);
      }
      console.error(`timed out waiting for ${formatValue(argument)}`);
      return false;
    }
    case 'report':
      for (const line of await board.command('report')) {
        if (line.group !== undefined) {
          const {kind: _kind, id: _id, cmd: _cmd, group, ...fields} = line;
          console.log(`[${group}] ${formatLine(fields)}`);
        }
      }
      return true;
    case 'ping': {
      const lines = await board.command('ping');
      console.log(formatLine(lines[lines.length - 1]));
      return true;
    }
    case 'sleep':
      await delay(Number(rest[0]) * 1000);
      return true;
    default:
      throw new Error(`unknown command ${verb}`);
  }
}

// Which kind of board to drive: as --board says, or the kind attached. A
// T-Deck is looked for first, since the Pico's discovery falls back to any
// one USB serial port, a T-Deck's included.
async function chooseBoardKind(flag: string | undefined): Promise<BoardKind> {
  if (flag !== undefined) {
    if (flag !== 'picocalc' && flag !== 'tdeck') {
      throw new Error(`--board is picocalc or tdeck, not ${formatValue(flag)}`);
    }
    return flag;
  }
  const tdecks = await esp32.listBoards();
  if (tdecks.length === 0) {
    return 'picocalc';
  }
  const picos = await listBoards({includeBootsel: true});
  if (picos.length > 0) {
    throw new Error(
      'Both a PicoCalc and a T-Deck are attached; choose with --board.',
    );
  }
  return 'tdeck';
}

async function main(): Promise<number> {
  const {values, positionals} = parseArgs({
    options: {
      attrs: {type: 'boolean', default: false},
      state: {type: 'string'},
      timeout: {type: 'string'},
      // Leave out the logs the board sends unasked.
      quiet: {type: 'boolean', default: false},
      // USB serial number of the board to use (falls back to YAX86_PICO_SERIAL
      // or YAX86_ESP32_SERIAL).
      serial: {type: 'string'},
      // picocalc or tdeck, when both kinds are attached.
      board: {type: 'string'},
    },
    allowPositionals: true,
  });
  if (positionals.length === 0) {
    console.error(
      'Usage: debug.ts [--board picocalc|tdeck] [--serial SERIAL] [--quiet] ' +
        'screen [--attrs] | ' +
        'screenshot FILE.png | type TEXT | key NAME [--state press|release] | ' +
        'wait PATTERN [--timeout SECONDS] | report | ping | run SCRIPT',
    );
    return 2;
  }
  const kind = await chooseBoardKind(values.board);
  let port: string;
  if (kind === 'tdeck') {
    port = await esp32.waitForPort(
      values.serial || process.env[esp32.kSerialEnv] || null,
    );
  } else {
    const serial = resolveSerial(values.serial);
    const picoPort = await waitForPort({serial});
    if (picoPort === null) {
      const boards =
        serial !== null
          ? populateBootselSerials(await listBoards({includeBootsel: true}))
          : [];
      throw new Error(formatNoPortError(serial, boards));
    }
    port = picoPort;
  }
  const board = new Board(port, values.quiet, kind);
  try {
    if (positionals[0] !== 'run') {
      const [verb, ...rest] = positionals;
      return (await runStep(board, verb, rest.join(' '), values)) ? 0 : 1;
    }
    const script = await fs.readFile(positionals[1], 'utf8');
    for (const raw of script.split('\n')) {
      const line = raw.trim();
      if (line === '' || line.startsWith('#')) {
        continue;
      }
      console.log(`> ${line}`);
      const space = line.indexOf(' ');
      const verb = space < 0 ? line : line.slice(0, space);
      const argument = space < 0 ? '' : line.slice(space + 1);
      // A script's waits take --timeout, which a long-running program needs;
      // --state and --attrs would apply to every step, so they do not.
      if (!(await runStep(board, verb, argument, {timeout: values.timeout}))) {
        return 1;
      }
    }
    return 0;
  } finally {
    board.close();
  }
}

if (import.meta.main) {
  (async () => {
    try {
      process.exit(await main());
    } catch (e: unknown) {
      console.error(e instanceof Error ? e.message : String(e));
      process.exit(2);
    }
  })();
}
