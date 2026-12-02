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
const fsSync = require('fs');
const os = require('os');
const path = require('path');
const {execFile, spawnSync} = require('child_process');
const {parseArgs, promisify} = require('util');
const {parseLine, toNumber} = require('../../pico/bench/logfmt');
const {delay, openPort} = require('../../pico/bench/serial');
const {render} = require('../../pico/bench/run');

const execFileAsync = promisify(execFile);

// The S3's USB Serial/JTAG, the same in the ROM bootloader and in the app.
const kVendorEspressif = 0x303a;
const kProductUSBSerialJTAG = 0x1001;
// How long to wait for the port to appear after a flash or a reset, how
// often to look, and how long to let it settle once it has.
const kPortWaitMs = 20000;
const kPortPollMs = 200;
const kPortSettleMs = 1000;
const kFlashBaud = '921600';
// How long to give the app to come up after a flash before asking for a run.
const kBootMs = 1000;
const kIoregMaxBuffer = 16 * 1024 * 1024;

// The S3s attached, each {serial, port}: from the I/O Registry on macOS and
// /dev/serial/by-id on Linux. The USB serial number is the chip's MAC.
async function listBoards() {
  if (process.platform === 'darwin') {
    let stdout;
    try {
      ({stdout} = await execFileAsync(
        'ioreg',
        ['-r', '-c', 'IOUSBHostDevice', '-l', '-w0'],
        {maxBuffer: kIoregMaxBuffer}
      ));
    } catch {
      return [];
    }
    // A device behind a hub is nested in the hub's subtree rather than listed
    // as a root, so each device's subtree is cut out by indentation: from its
    // node to the next node no deeper than it. Its own properties come before
    // its children's, and its serial port's node is among the children.
    const lines = stdout.split('\n');
    const nodeIndent = (line) => {
      const m = line.match(/^([ |]*)\+-o /);
      return m === null ? null : m[1].length;
    };
    const boards = [];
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
      const find = (re) => {
        const m = block.match(re);
        return m === null ? null : m[1];
      };
      const vid = Number(find(/"idVendor"\s*=\s*(0x[0-9a-fA-F]+|\d+)/));
      const pid = Number(find(/"idProduct"\s*=\s*(0x[0-9a-fA-F]+|\d+)/));
      if (vid !== kVendorEspressif || pid !== kProductUSBSerialJTAG) {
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
  let names;
  try {
    names = await fs.readdir(dir);
  } catch {
    return [];
  }
  return names
    .filter((name) => name.startsWith('usb-Espressif_USB_JTAG'))
    .map((name) => ({
      serial: (name.match(/_([0-9A-F:]+)-if\d+$/i) || [])[1] || null,
      port: fsSync.realpathSync(path.join(dir, name)),
    }));
}

// The port of the one board attached, or of the one whose serial is given.
async function waitForPort(serial) {
  const end = Date.now() + kPortWaitMs;
  let first = true;
  while (Date.now() < end) {
    const boards = (await listBoards()).filter(
      (board) =>
        board.port !== null &&
        (serial === null ||
          (board.serial || '').toUpperCase() === serial.toUpperCase())
    );
    if (boards.length > 1) {
      throw new Error(
        'More than one ESP32-S3 is attached; choose one with --serial:\n' +
          boards.map((b) => `  ${b.serial}  ${b.port}`).join('\n')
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
      : `No ESP32-S3 with serial ${serial} found on USB.`
  );
}

// ESP-IDF's Python, which has esptool: the one export.sh set up, or the
// newest under ~/.espressif.
function findPython() {
  if (process.env.IDF_PYTHON_ENV_PATH) {
    return path.join(process.env.IDF_PYTHON_ENV_PATH, 'bin', 'python');
  }
  const root = path.join(os.homedir(), '.espressif', 'python_env');
  let envs = [];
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

function flash(buildDir, port) {
  const result = spawnSync(
    findPython(),
    [
      '-m', 'esptool', '--chip', 'esp32s3', '-p', port, '-b', kFlashBaud,
      '--before', 'default-reset', '--after', 'watchdog-reset',
      'write-flash', '@flash_args',
    ],
    {cwd: buildDir, stdio: ['ignore', 'inherit', 'inherit']}
  );
  if (result.status !== 0) {
    throw new Error(`esptool failed with status ${result.status}`);
  }
}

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
  const serial = values.serial || process.env.YAX86_ESP32_SERIAL || null;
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
