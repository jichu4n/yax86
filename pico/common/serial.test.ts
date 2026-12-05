#!/usr/bin/env node

// Unit tests for pico/common/serial.ts board discovery, serial selection and
// error formatting. Run with `node --test pico/common/serial.test.ts` or
// directly.

import assert from 'node:assert/strict';
import {test} from 'node:test';
import * as serial from './serial.ts';
import type {BoardInfo} from './serial.ts';

const kRP2040Board: BoardInfo = {
  serial: 'E66488C15F7D2839',
  chip: 'RP2040',
  port: '/dev/ttyACM1',
  bootsel: false,
  bus: null,
  address: null,
};

const kRP2350Board: BoardInfo = {
  serial: 'FE0529B6D81B6A87',
  chip: 'RP2350',
  port: '/dev/ttyACM0',
  bootsel: false,
  bus: null,
  address: null,
};

// Representative `ioreg -r -c IOUSBHostDevice -l -w0` output: a USB hub
// containing a Pico (which also appears as its own top-level IOUSBHostDevice
// block), a Pico 2 using hex VID/PID and kUSBSerialNumberString, a Raspberry
// Pi Debug Probe (excluded), and RP2040/RP2350 BOOTSEL devices.
const kIoregFixture = `
+-o USB2.0 Hub@02100000  <class IOUSBHostDevice, id 0x100001000>
  | {
  |   "idVendor" = 1507
  |   "idProduct" = 1544
  | }
  +-o AppleUSB20Hub@02100000  <class AppleUSB20Hub, id 0x100001001>
    +-o AppleUSB20HubPort@02110000  <class AppleUSB20HubPort, id 0x100001002>
      +-o Pico@02110000  <class IOUSBHostDevice, id 0x100001234>
        | {
        |   "idVendor" = 11914
        |   "idProduct" = 10
        |   "USB Serial Number" = "E66488C15F7D2839"
        | }
        +-o IOSerialBSDClient  <class IOSerialBSDClient, id 0x100001235>
          {
            "IOCalloutDevice" = "/dev/cu.usbmodem1101"
          }

+-o Pico@02110000  <class IOUSBHostDevice, id 0x100001234>
  | {
  |   "idVendor" = 11914
  |   "idProduct" = 10
  |   "USB Serial Number" = "E66488C15F7D2839"
  | }
  +-o IOUSBHostInterface@0  <class IOUSBHostInterface, id 0x100001236>
    +-o IOSerialBSDClient  <class IOSerialBSDClient, id 0x100001235>
      {
        "IOCalloutDevice" = "/dev/cu.usbmodem1101"
      }

+-o Pico@02120000  <class IOUSBHostDevice, id 0x100001240>
  | {
  |   "idVendor" = 0x2e8a
  |   "idProduct" = 0x0009
  |   "kUSBSerialNumberString" = "FE0529B6D81B6A87"
  | }
  +-o IOUSBHostInterface@0  <class IOUSBHostInterface, id 0x100001241>
    +-o IOSerialBSDClient  <class IOSerialBSDClient, id 0x100001242>
      {
        "IOCalloutDevice" = "/dev/cu.usbmodem1201"
      }

+-o Debug Probe@02130000  <class IOUSBHostDevice, id 0x100001250>
  | {
  |   "idVendor" = 11914
  |   "idProduct" = 12
  |   "USB Serial Number" = "PROBE1234"
  | }
  +-o IOSerialBSDClient  <class IOSerialBSDClient, id 0x100001251>
    {
      "IOCalloutDevice" = "/dev/cu.usbmodem1301"
    }

+-o RP2 Boot@02140000  <class IOUSBHostDevice, id 0x100001260>
  | {
  |   "idVendor" = 11914
  |   "idProduct" = 3
  |   "USB Serial Number" = "E0C9125B0D9B"
  | }

+-o RP2350 Boot@02150000  <class IOUSBHostDevice, id 0x100001270>
  | {
  |   "idVendor" = 11914
  |   "idProduct" = 15
  |   "USB Serial Number" = "ABCD1234ABCD1234"
  | }
`;

test('resolveSerial prefers flag over YAX86_PICO_SERIAL and allows clearing', () => {
  const saved = process.env[serial.kSerialEnv];
  try {
    delete process.env[serial.kSerialEnv];
    assert.equal(serial.resolveSerial(undefined), null);
    assert.equal(serial.resolveSerial(''), null);
    assert.equal(serial.resolveSerial('ABC'), 'ABC');

    process.env[serial.kSerialEnv] = 'ENV123';
    assert.equal(serial.resolveSerial(undefined), 'ENV123');
    assert.equal(serial.resolveSerial('FLAG456'), 'FLAG456');
    assert.equal(serial.resolveSerial(''), null);
  } finally {
    if (saved === undefined) {
      delete process.env[serial.kSerialEnv];
    } else {
      process.env[serial.kSerialEnv] = saved;
    }
  }
});

test('parseIoregUSBDevices parses CDC boards and skips hubs and non-Pico devices', () => {
  const cdcOnly = serial.parseIoregUSBDevices(kIoregFixture, false);
  assert.deepEqual(
    cdcOnly.map((b) => [b.serial, b.chip, b.port, b.bootsel]),
    [
      ['E66488C15F7D2839', 'RP2040', '/dev/cu.usbmodem1101', false],
      ['FE0529B6D81B6A87', 'RP2350', '/dev/cu.usbmodem1201', false],
    ],
  );

  const withBootsel = serial.parseIoregUSBDevices(kIoregFixture, true);
  assert.deepEqual(
    withBootsel.map((b) => [b.serial, b.chip, b.port, b.bootsel]),
    [
      [null, 'RP2040', null, true],
      ['ABCD1234ABCD1234', 'RP2350', null, true],
      ['E66488C15F7D2839', 'RP2040', '/dev/cu.usbmodem1101', false],
      ['FE0529B6D81B6A87', 'RP2350', '/dev/cu.usbmodem1201', false],
    ],
  );
});

test('waitForPort returns single board port with no serial', async () => {
  const port = await serial.waitForPort({
    list: async () => [kRP2040Board],
    fallbackPorts: async () => [],
    timeoutMs: 500,
  });
  assert.equal(port, '/dev/ttyACM1');
});

test('waitForPort refuses with multiple boards and no serial', async () => {
  await assert.rejects(
    () =>
      serial.waitForPort({
        list: async () => [kRP2040Board, kRP2350Board],
        fallbackPorts: async () => [],
        timeoutMs: 500,
      }),
    /multiple Pico boards connected:[\s\S]*E66488C15F7D2839\s+RP2040[\s\S]*FE0529B6D81B6A87\s+RP2350[\s\S]*YAX86_PICO_SERIAL/,
  );
});

test('waitForPort selects matching board by serial case-insensitively', async () => {
  const list = async () => [kRP2040Board, kRP2350Board];
  assert.equal(
    await serial.waitForPort({
      serial: 'e66488c15f7d2839',
      list,
      fallbackPorts: async () => [],
      timeoutMs: 500,
    }),
    '/dev/ttyACM1',
  );
  assert.equal(
    await serial.waitForPort({
      serial: 'FE0529B6D81B6A87',
      list,
      fallbackPorts: async () => [],
      timeoutMs: 500,
    }),
    '/dev/ttyACM0',
  );
});

test('waitForPort falls back to single /dev port when discovery finds nothing', async () => {
  const port = await serial.waitForPort({
    list: async () => [],
    fallbackPorts: async () => ['/dev/cu.usbmodem1101'],
    timeoutMs: 500,
  });
  assert.equal(port, '/dev/cu.usbmodem1101');
});

test('waitForPort does not fall back when multiple /dev ports exist or serial is requested', async () => {
  assert.equal(
    await serial.waitForPort({
      list: async () => [],
      fallbackPorts: async () => [
        '/dev/cu.usbmodem1101',
        '/dev/cu.usbmodem1201',
      ],
      timeoutMs: 50,
    }),
    null,
  );
  assert.equal(
    await serial.waitForPort({
      serial: 'E66488C15F7D2839',
      list: async () => [],
      fallbackPorts: async () => ['/dev/cu.usbmodem1101'],
      timeoutMs: 50,
    }),
    null,
  );
});

test('waitForPort does not fall back while a discovered board is in BOOTSEL', async () => {
  const bootselBoard: BoardInfo = {
    serial: 'FE0529B6D81B6A87',
    chip: 'RP2350',
    port: null,
    bootsel: true,
    bus: null,
    address: null,
  };
  assert.equal(
    await serial.waitForPort({
      list: async () => [bootselBoard],
      fallbackPorts: async () => ['/dev/ttyACM0'],
      timeoutMs: 50,
    }),
    null,
  );
});

test('formatNoPortError and formatMultipleBoardsError format clear messages', () => {
  assert.match(serial.formatNoPortError(null), /^no \/dev\//);
  assert.equal(
    serial.formatNoPortError('MISSING', []),
    'no Pico with serial MISSING appeared',
  );
  assert.match(
    serial.formatNoPortError('MISSING', [kRP2040Board, kRP2350Board]),
    /no Pico with serial MISSING appeared\nConnected boards:\n  E66488C15F7D2839/,
  );
  const bootselMessage = serial.formatMultipleBoardsError([
    {...kRP2040Board, serial: null, port: null, bootsel: true},
    kRP2350Board,
  ]);
  assert.match(bootselMessage, /\(unknown serial\)\s+RP2040\s+BOOTSEL/);
  assert.match(bootselMessage, /FE0529B6D81B6A87\s+RP2350\s+\/dev\/ttyACM0/);
});
