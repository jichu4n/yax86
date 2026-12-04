#!/usr/bin/env node

// Drives the PicoCalc runtime (pico/picocalc) or the T-Deck runtime
// (esp32/tdeck) over USB serial: reads its screen, presses keys for the guest
// and asks for its report, through the debug protocol in
// shared/debug/debug_protocol.h.
//
//   ./tools/debug.ts [--board picocalc|tdeck] [--serial SERIAL] screen [--attrs]
//   ./tools/debug.ts screenshot screen.png
//   ./tools/debug.ts type 'DIR C:\r'
//   ./tools/debug.ts key f6 [--state press|release]
//   ./tools/debug.ts wait 'A>' [--timeout SECONDS]
//   ./tools/debug.ts report
//   ./tools/debug.ts ping
//   ./tools/debug.ts run SCRIPT [--timeout SECONDS]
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
// characters themselves. A pattern to wait for is a JavaScript regular
// expression, matched against the screen's rows joined by newlines, each row
// padded with spaces to the screen's width, and with ^ and $ matching at the
// start and end of each row.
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
// shared/serial.ts. Lines the board sends unasked - its logs - are shown as
// they come.

import fs from 'node:fs/promises';
import {parseArgs} from 'node:util';
import zlib from 'node:zlib';
import {formatLine, formatValue} from '../shared/logfmt.ts';
import {delay} from '../shared/serial.ts';
import {Board} from '../shared/debug/client.ts';
import type {BoardKind, ScreenData} from '../shared/debug/client.ts';
import * as pico from '../pico/common/serial.ts';
import * as esp32 from '../esp32/common/serial.ts';

// How often a wait looks at the screen, and how long it waits by default.
const kWaitPollMs = 250;
const kDefaultWaitSeconds = 30;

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
      const shot = await board.screenshot();
      await fs.writeFile(rest[0], encodePNG(shot.width, shot.height, shot.rgb));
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
  const picos = await pico.listBoards({includeBootsel: true});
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
    const serial = pico.resolveSerial(values.serial);
    const picoPort = await pico.waitForPort({serial});
    if (picoPort === null) {
      const boards =
        serial !== null
          ? pico.populateBootselSerials(
              await pico.listBoards({includeBootsel: true}),
            )
          : [];
      throw new Error(pico.formatNoPortError(serial, boards));
    }
    port = picoPort;
  }
  const board = new Board(port, kind, {
    onLog: values.quiet
      ? undefined
      : (line) => {
          process.stderr.write(line + '\n');
        },
  });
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
