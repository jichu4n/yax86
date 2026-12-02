#!/usr/bin/env node

// Flashes the T-Deck runtime onto an attached T-Deck, with no button pressed.
//
//   ./esp32/tdeck/flash.js [--serial MAC] [BUILD_DIR]
//
// BUILD_DIR defaults to build-esp32/tdeck, where build.sh builds. Then drive
// it with pico/picocalc/debug.js.

const path = require('path');
const {parseArgs} = require('util');
const {kSerialEnv, waitForPort, flash} = require('../common/serial');

async function main() {
  const {values, positionals} = parseArgs({
    options: {serial: {type: 'string'}},
    allowPositionals: true,
  });
  const buildDir = path.resolve(
    positionals[0] ?? path.join(__dirname, '..', '..', 'build-esp32', 'tdeck')
  );
  const serial = values.serial || process.env[kSerialEnv] || null;
  flash(buildDir, await waitForPort(serial));
}

main().catch((e) => {
  console.error(e.message);
  process.exit(2);
});
