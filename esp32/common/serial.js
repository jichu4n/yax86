// ESP32-S3 boards on USB, for esp32/bench/run.js, esp32/tdeck/flash.js and
// pico/picocalc/debug.js: finding an S3 by its USB Serial/JTAG, which it has
// in the ROM's bootloader and in the app alike, and flashing a build with
// ESP-IDF's esptool. Opening the port is pico/bench/serial.js's openPort(),
// which does not reset the chip (esp32/bench/AGENTS.md).

const fs = require('fs/promises');
const fsSync = require('fs');
const os = require('os');
const path = require('path');
const {execFile, spawnSync} = require('child_process');
const {promisify} = require('util');
const {delay} = require('../../pico/bench/serial');

const execFileAsync = promisify(execFile);

// The environment variable naming the board's USB serial number, its MAC,
// when more than one S3 is attached.
const kSerialEnv = 'YAX86_ESP32_SERIAL';

// The S3's USB Serial/JTAG, the same in the ROM bootloader and in the app.
const kVendorEspressif = 0x303a;
const kProductUSBSerialJTAG = 0x1001;
// How long to wait for the port to appear after a flash or a reset, how
// often to look, and how long to let it settle once it has.
const kPortWaitMs = 20000;
const kPortPollMs = 200;
const kPortSettleMs = 1000;
const kFlashBaud = '921600';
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

module.exports = {kSerialEnv, listBoards, waitForPort, findPython, flash};
