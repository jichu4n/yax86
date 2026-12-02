#!/usr/bin/env node

// Flashes an image onto an attached ESP32-S3 and runs dos-boot on it.
//
//   ./run.js [--runs N] [--serial MAC] ../../build-esp32/psram-iram/O3
//
// Takes the build directory, whose flash_args say what goes where, and flashes
// it with ESP-IDF's esptool through the S3's USB Serial/JTAG, which resets the
// chip into its bootloader and back with no button pressed. esptool leaves
// the chip with a watchdog reset, since its RTS reset can leave it in the
// ROM's download mode on this port (esp32/bench/AGENTS.md).
//
// The firmware waits for "id=N cmd=run" for each run, so --runs N runs the
// same image N times and reports their spread, without flashing again. Every
// line about a run carries its id, and lines with another id - left from a
// run an abandoned capture asked for - are shown but not taken as this run's.
//
// What the firmware prints is logfmt, shown as pico/bench/run.js shows it;
// --out saves the lines as they came, and --json prints each as JSON.

const fs = require('fs/promises');
const path = require('path');
const {parseArgs} = require('util');
const {parseLine, toNumber} = require('../../pico/bench/logfmt');
const {delay, openPort} = require('../../pico/bench/serial');
const {render} = require('../../pico/bench/run');
const {kSerialEnv, waitForPort, flash} = require('../common/serial');

// How long to give the app to come up after a flash before asking for a run.
const kBootMs = 1000;

// Ask for one run, with the given id, and capture it, up to its event=done or
// the budget.
function captureRun(connection, onLine, id, budgetMs) {
  return new Promise((resolve) => {
    let finished = false;
    const finish = (record) => {
      if (!finished) {
        finished = true;
        clearTimeout(timer);
        resolve(record);
      }
    };
    onLine.current = (line, record) => {
      if (record === null || record.module !== 'bench' || record.id !== id) {
        return;
      }
      if (record.event === 'result') {
        onLine.result = record;
      }
      if (record.event === 'done') {
        finish(onLine.result || null);
      }
    };
    onLine.closed = () => finish(null);
    const timer = setTimeout(() => finish(null), budgetMs);
    connection.write(`id=${id} cmd=run`).catch(() => finish(null));
  });
}

async function main() {
  const {values, positionals} = parseArgs({
    options: {
      runs: {type: 'string', default: '1'},
      // Seconds to allow each run.
      timeout: {type: 'string', default: '120'},
      out: {type: 'string'},
      'no-flash': {type: 'boolean', default: false},
      json: {type: 'boolean', default: false},
      // The board's USB serial number, its MAC, when more than one is attached.
      serial: {type: 'string'},
    },
    allowPositionals: true,
  });
  if (positionals.length !== 1) {
    console.error(
      'Usage: run.js [--runs N] [--serial MAC] [--timeout SECONDS] ' +
        '[--out FILE] [--no-flash] [--json] BUILD_DIR'
    );
    process.exit(2);
  }
  const buildDir = path.resolve(positionals[0]);
  const serial = values.serial || process.env[kSerialEnv] || null;
  const numRuns = Number(values.runs);

  if (!values['no-flash']) {
    flash(buildDir, await waitForPort(serial));
  }
  const port = await waitForPort(serial);

  const lines = [];
  const onLine = {current: () => {}, closed: () => {}, result: null};
  const connection = openPort(
    port,
    (line) => {
      lines.push(line);
      const record = parseLine(line);
      if (values.json) {
        if (record !== null) {
          process.stdout.write(JSON.stringify(record) + '\n');
        }
      } else {
        process.stdout.write(record !== null ? render(record) : line + '\n');
      }
      onLine.current(line, record);
    },
    () => onLine.closed()
  );
  await delay(kBootMs);
  // Ids differ from one invocation to the next, so that a run asked for by an
  // earlier capture is never taken for one of these.
  const firstId = Date.now() % 1000000;

  const results = [];
  for (let i = 0; i < numRuns; ++i) {
    onLine.result = null;
    const result = await captureRun(
      connection,
      onLine,
      String(firstId + i),
      Number(values.timeout) * 1000
    );
    if (result === null || result.completed !== 'true') {
      console.error(`\nRun ${i + 1} did not complete.`);
      break;
    }
    results.push(result);
  }
  connection.close();
  if (values.out) {
    await fs.writeFile(values.out, lines.join('\n') + '\n', 'utf8');
  }

  if (results.length > 1) {
    const seconds = results.map((r) => toNumber(r.elapsed_us) / 1e6);
    const min = Math.min(...seconds);
    const max = Math.max(...seconds);
    const counts = new Set(results.map((r) => `${r.instructions}/${r.cycles}`));
    console.log(
      `\n${results.length} runs: ${seconds.map((s) => s.toFixed(6)).join(', ')}` +
        ` s; spread ${((100 * (max - min)) / min).toFixed(4)}%` +
        `; counts ${counts.size === 1 ? 'identical' : 'DIFFER'}`
    );
  }
  return results.length === numRuns ? 0 : 1;
}

if (require.main === module) {
  (async () => {
    try {
      process.exit(await main());
    } catch (e) {
      console.error(e.message);
      process.exit(2);
    }
  })();
}
