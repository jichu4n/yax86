#!/usr/bin/env node

// Unit tests for shared/debug/client.ts with an in-memory mock port.

import assert from 'node:assert/strict';
import {test} from 'node:test';
import {parseLine} from '../logfmt.ts';
import type {PortConnection} from '../serial.ts';
import {Board} from './client.ts';
import type {BoardKind} from './client.ts';

interface MockPort {
  sent: string[];
  logs: string[];
  board: Board;
}

function createMockBoard(
  kind: BoardKind,
  respond: (line: string, send: (reply: string) => void) => void,
): MockPort {
  const sent: string[] = [];
  const logs: string[] = [];
  let emit: (line: string) => void = () => {};
  const board = new Board('/dev/null', kind, {
    onLog: (line) => logs.push(line),
    open: (_port, onLine): PortConnection => {
      emit = onLine;
      return {
        write: async (line) => {
          sent.push(line);
          queueMicrotask(() => respond(line, emit));
        },
        close: () => {},
      };
    },
  });
  return {sent, logs, board};
}

test('Board.command correlates replies by id and forwards logs', async () => {
  const {sent, logs, board} = createMockBoard('picocalc', (line, send) => {
    const req = parseLine(line);
    assert.ok(req !== null);
    send('kind=log level=info module=boot event=hello');
    send(`kind=reply id=${req.id} cmd=${req.cmd} status=ok`);
  });

  const lines = await board.command('ping');
  assert.equal(sent.length, 1);
  assert.equal(sent[0], 'id=1 cmd=ping');
  assert.equal(lines.length, 1);
  assert.equal(lines[0].status, 'ok');
  assert.deepEqual(logs, ['kind=log level=info module=boot event=hello']);
  board.close();
});

test('Board.screen decodes CP437 characters and optional attributes', async () => {
  const {board} = createMockBoard('picocalc', (line, send) => {
    const req = parseLine(line);
    assert.ok(req !== null);
    send(
      `kind=reply id=${req.id} cmd=screen mode=0x03 columns=3 rows=2 cursor_row=1 cursor_column=2`,
    );
    // "A>" + CP437 0x01 ('☺')
    send(`kind=reply id=${req.id} cmd=screen row=0 chars=413E01`);
    send(`kind=reply id=${req.id} cmd=screen row=0 attrs=07070F`);
    send(`kind=reply id=${req.id} cmd=screen row=1 chars=424320`);
    send(`kind=reply id=${req.id} cmd=screen row=1 attrs=070707`);
    send(`kind=reply id=${req.id} cmd=screen status=ok`);
  });

  const screen = await board.screen(true);
  assert.equal(screen.header.mode, '0x03');
  assert.equal(screen.header.cursor_row, '1');
  assert.deepEqual(screen.text, ['A>☺', 'BC ']);
  assert.deepEqual(screen.attributes, ['07070F', '070707']);
  board.close();
});

test('Board.screenshot decodes RGB565 run-length lines', async () => {
  const {board} = createMockBoard('tdeck', (line, send) => {
    const req = parseLine(line);
    assert.ok(req !== null);
    send(
      `kind=reply id=${req.id} cmd=screenshot width=2 height=2 format=rgb565_runs`,
    );
    // 2 pure-red pixels (0xF800, len-1=0x01), 1 pure-green (0x07E0, 0x00),
    // 1 pure-blue (0x001F, 0x00).
    send(`kind=reply id=${req.id} cmd=screenshot runs=F8000107E000001F00`);
    send(`kind=reply id=${req.id} cmd=screenshot status=ok`);
  });

  const shot = await board.screenshot();
  assert.equal(shot.width, 2);
  assert.equal(shot.height, 2);
  assert.deepEqual(
    [...shot.rgb],
    [255, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255],
  );
  board.close();
});

test('Board.type wraps shifted chars on picocalc and sends whole on tdeck', async () => {
  const pico = createMockBoard('picocalc', (line, send) => {
    const req = parseLine(line);
    assert.ok(req !== null);
    send(`kind=reply id=${req.id} cmd=key status=ok`);
  });
  await pico.board.type('A!\r');
  assert.deepEqual(pico.sent, [
    'id=1 cmd=key name=shift state=press',
    'id=2 cmd=key name=A',
    'id=3 cmd=key name=shift state=release',
    'id=4 cmd=key name=shift state=press',
    'id=5 cmd=key name=!',
    'id=6 cmd=key name=shift state=release',
    'id=7 cmd=key name=enter',
  ]);
  pico.board.close();

  const tdeck = createMockBoard('tdeck', (line, send) => {
    const req = parseLine(line);
    assert.ok(req !== null);
    send(`kind=reply id=${req.id} cmd=key status=ok`);
  });
  await tdeck.board.type('A!\r');
  assert.deepEqual(tdeck.sent, [
    'id=1 cmd=key name=A',
    'id=2 cmd=key name=!',
    'id=3 cmd=key name=enter',
  ]);
  tdeck.board.close();
});
