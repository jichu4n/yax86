// Client for the board debug protocol (shared/debug/debug_protocol.h):
// sends commands, collects replies by id, decodes text screens and RGB565
// run-length screenshots, and translates text into board key commands.

import {formatLine, formatValue, parseLine, toNumber} from '../logfmt.ts';
import type {LogfmtRecord} from '../logfmt.ts';
import {delay, openPort} from '../serial.ts';
import type {PortConnection} from '../serial.ts';

// The kinds of board this drives, which type text differently.
export type BoardKind = 'picocalc' | 'tdeck';

export interface ScreenData {
  header: LogfmtRecord;
  text: string[];
  attributes: string[];
}

export interface ScreenshotData {
  width: number;
  height: number;
  rgb: Buffer;
}

export interface BoardOptions {
  // Called for lines that are not replies to an in-flight command (such as
  // board logs). Omit to discard them.
  onLog?: (line: string) => void;
  // Override how the serial port is opened (used by unit tests).
  open?: (
    port: string,
    onLine: (line: string) => void,
    onClose?: () => void,
  ) => PortConnection;
}

interface PendingRequest {
  lines: LogfmtRecord[];
  timer: ReturnType<typeof setTimeout>;
  resolve: (lines: LogfmtRecord[]) => void;
}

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

// How long a command may take to be answered.
const kReplyTimeoutMs = 5000;
// Reading the panel back and sending it takes about two seconds.
const kScreenshotTimeoutMs = 30000;

// A connection to the board: sends commands and collects their replies.
export class Board {
  kind: BoardKind;
  nextId: number;
  waiting: Map<string, PendingRequest>;
  connection: PortConnection;
  onLog: ((line: string) => void) | undefined;

  constructor(port: string, kind: BoardKind, options: BoardOptions = {}) {
    this.kind = kind;
    this.nextId = 1;
    this.waiting = new Map();
    this.onLog = options.onLog;
    const opener = options.open ?? openPort;
    this.connection = opener(port, (line) => this.onLine(line));
  }

  onLine(line: string): void {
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
    if (this.onLog !== undefined) {
      this.onLog(line);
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

  // The panel, decoded into 8-bit RGB triples.
  async screenshot(): Promise<ScreenshotData> {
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
    return {width, height, rgb};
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
