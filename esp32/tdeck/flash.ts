#!/usr/bin/env node

// Flashes the T-Deck runtime onto an attached T-Deck, with no button pressed.
//
//   ./esp32/tdeck/flash.ts [--serial MAC] [BUILD_DIR]
//
// BUILD_DIR defaults to build-esp32/tdeck, where build.sh builds. Then drive
// it with pico/picocalc/debug.ts.

import path from 'node:path';
import {parseArgs} from 'node:util';
import {kSerialEnv, waitForPort, flash} from '../common/serial.ts';

async function main(): Promise<void> {
  const {values, positionals} = parseArgs({
    options: {serial: {type: 'string'}},
    allowPositionals: true,
  });
  const buildDir = path.resolve(
    positionals[0] ?? path.join(import.meta.dirname, '..', '..', 'build-esp32', 'tdeck'),
  );
  const serial = values.serial || process.env[kSerialEnv] || null;
  flash(buildDir, await waitForPort(serial));
}

main().catch((e: unknown) => {
  console.error(e instanceof Error ? e.message : String(e));
  process.exit(2);
});
