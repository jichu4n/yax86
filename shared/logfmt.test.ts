#!/usr/bin/env node

// Unit tests for shared/logfmt.ts.

import assert from 'node:assert/strict';
import {test} from 'node:test';
import {formatLine, formatValue, parseLine, toNumber} from './logfmt.ts';

test('parseLine parses bare, quoted and escaped values', () => {
  assert.deepEqual(parseLine('id=7 cmd=screen attrs=true'), {
    id: '7',
    cmd: 'screen',
    attrs: 'true',
  });
  assert.deepEqual(
    parseLine('a="hello world" b="quote\\"slash\\\\" c="hex\\x0A\\x7F" empty=""'),
    {
      a: 'hello world',
      b: 'quote"slash\\',
      c: 'hex\n\x7f',
      empty: '',
    },
  );
});

test('parseLine rejects empty, malformed and unclosed lines', () => {
  assert.equal(parseLine(''), null);
  assert.equal(parseLine('   '), null);
  assert.equal(parseLine('not_a_pair'), null);
  assert.equal(parseLine('=value'), null);
  assert.equal(parseLine('key="unterminated'), null);
});

test('formatValue and formatLine round-trip through parseLine', () => {
  assert.equal(formatValue('simple'), 'simple');
  assert.equal(formatValue(''), '""');
  assert.equal(formatValue('a b=c'), '"a b=c"');
  assert.equal(formatValue('q"\\'), '"q\\"\\\\"');
  assert.equal(formatValue('\r\n'), '"\\x0D\\x0A"');

  const record = {
    id: '12',
    cmd: 'key',
    name: 'a b',
    empty: '',
    esc: 'x"\\y',
  };
  assert.deepEqual(parseLine(formatLine(record)), record);
});

test('toNumber handles decimal, hex and undefined', () => {
  assert.equal(toNumber(undefined), undefined);
  assert.equal(toNumber('42'), 42);
  assert.equal(toNumber('0x03'), 3);
  assert.equal(toNumber('0xFF'), 255);
});
