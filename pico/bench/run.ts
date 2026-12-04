#!/usr/bin/env node

import fs from 'node:fs/promises';
import {parseArgs} from 'node:util';
import {parseLine} from '../../shared/logfmt.ts';
import {openPort} from '../../shared/serial.ts';
import type {PortConnection} from '../../shared/serial.ts';
import {render} from '../../shared/bench-output.ts';
import {
  resolveSerial,
  listBoards,
  populateBootselSerials,
  formatNoPortError,
  waitForPort,
  resolveFlashSerial,
  flash,
} from '../common/serial.ts';

// Flashes an image onto an attached Pico and captures what it prints.
//
//   ./run.ts [--serial SERIAL] ../../build-pico/O3/yax86_pico_bench.uf2
//
// With more than one board connected, choose one with --serial or
// YAX86_PICO_SERIAL (passed to picotool as --ser and matched in
// pico/common/serial.ts).
//
// What the firmware prints is logfmt, a line per record - see "util -
// logging" in core/AGENTS.md. Reports are shown as tables, and the bench's result
// with the figures a PR reports worked out from it; --json prints each record
// as a JSON object instead. --out saves the lines as they came.
//
// The run is over at the line with event=done. The PicoCalc's report is the
// answer to a command, so at that point it is asked for one, which ends the
// capture once it is in; the bench says everything unasked, and is done.
//
// The board is rebooted into BOOTSEL with picotool rather than by hand, so a
// run needs no button press:
//
//   picotool reboot -u -f && sleep 3 && picotool load -x <image>.uf2

// The id run.ts asks for the PicoCalc's report with.
const kReportCommandId = '1';

interface CaptureResult {
  lines: string[];
  done: boolean;
}

// Read from the port until the run is over, or time runs out. Returns the
// captured lines, which are shown as they arrive so that a long run can be
// watched: rendered, or as JSON if json is set. A line that is not logfmt is
// shown as it is.
function capture(
  port: string,
  budgetMs: number,
  json: boolean,
): Promise<CaptureResult> {
  return new Promise((resolve) => {
    const lines: string[] = [];
    let done = false;
    let finished = false;
    let timer: ReturnType<typeof setTimeout> | null = null;
    let connection: PortConnection | null = null;
    const finish = (timedOut: boolean): void => {
      if (finished) {
        return;
      }
      finished = true;
      if (timer !== null) {
        clearTimeout(timer);
      }
      connection?.close();
      if (timedOut) {
        process.stdout.write(
          `\n[timed out after ${(budgetMs / 1000).toFixed(0)}s; ` +
            `${lines.length} lines]\n`,
        );
      }
      resolve({lines, done});
    };
    connection = openPort(
      port,
      (line) => {
        lines.push(line);
        const record = parseLine(line);
        if (json) {
          if (record !== null) {
            process.stdout.write(JSON.stringify(record) + '\n');
          }
        } else {
          process.stdout.write(record !== null ? render(record) : line + '\n');
        }
        if (record === null) {
          return;
        }
        if (record.event === 'done') {
          if (record.module === 'bench') {
            done = true;
            finish(false);
          } else {
            connection
              ?.write(`id=${kReportCommandId} cmd=report`)
              .catch(() => finish(false));
          }
        } else if (
          record.kind === 'reply' &&
          record.id === kReportCommandId &&
          record.status !== undefined
        ) {
          done = record.status === 'ok';
          finish(false);
        }
      },
      () => finish(false),
    );
    timer = setTimeout(() => finish(true), budgetMs);
  });
}

async function main(): Promise<number> {
  const {values, positionals} = parseArgs({
    options: {
      // Seconds to wait for the run to finish.
      timeout: {type: 'string', default: '180'},
      // Also write the captured output to this file.
      out: {type: 'string'},
      // Capture from a board that is already running the image.
      'no-flash': {type: 'boolean', default: false},
      // Print each record as a JSON object rather than rendering it.
      json: {type: 'boolean', default: false},
      // USB serial number of the board to use (falls back to YAX86_PICO_SERIAL).
      serial: {type: 'string'},
    },
    allowPositionals: true,
  });
  if (positionals.length !== 1) {
    console.error(
      'Usage: run.ts [--serial SERIAL] [--timeout SECONDS] [--out FILE] ' +
        '[--no-flash] [--json] IMAGE.uf2',
    );
    process.exit(2);
  }
  const [uf2FilePath] = positionals;
  const serial = resolveSerial(values.serial);

  if (!values['no-flash']) {
    const flashSerial = await resolveFlashSerial(serial);
    await flash(uf2FilePath, flashSerial);
  }
  const port = await waitForPort({serial});
  if (port === null) {
    const boards =
      serial !== null
        ? populateBootselSerials(await listBoards({includeBootsel: true}))
        : [];
    throw new Error(formatNoPortError(serial, boards));
  }
  const {lines, done} = await capture(
    port,
    Number(values.timeout) * 1000,
    values.json,
  );
  if (values.out) {
    await fs.writeFile(values.out, lines.join('\n') + '\n', 'utf8');
  }
  return done ? 0 : 1;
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
