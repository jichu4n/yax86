// Renders logfmt records from bench harnesses and runtime reports into tables
// and one-line summaries, deriving the figures a performance PR reports.

import {formatLine, toNumber} from './logfmt.ts';
import type {LogfmtRecord} from './logfmt.ts';

// A real 8088's clock, which "vs a real 8088" is against.
const k8088Hz = 4.77e6;
// The pairs a log or a reply line starts with, which a table leaves out.
const kPrefixKeys = new Set([
  'kind',
  'level',
  'module',
  'event',
  'tick',
  'id',
  'cmd',
  'group',
]);

// The figures a performance PR reports, from a bench result's integers:
// seconds, emulated MHz, MIPS and the speed against a real 8088.
export function benchFigures(record: LogfmtRecord): [string, string][] {
  const us = toNumber(record.elapsed_us);
  const cycles = toNumber(record.cycles);
  const instructions = toNumber(record.instructions);
  if (
    us === undefined ||
    cycles === undefined ||
    instructions === undefined ||
    !(us > 0)
  ) {
    return [];
  }
  const seconds = us / 1e6;
  return [
    ['seconds', seconds.toFixed(6)],
    ['emulated_mhz', (cycles / us).toFixed(3)],
    ['mips', (instructions / us).toFixed(3)],
    ['vs_8088', `${((100 * cycles) / k8088Hz / seconds).toFixed(1)}%`],
  ];
}

// How a record is shown: a group of a report, or the bench's header or
// result, as a table of its fields, and anything else as one line.
export function render(record: LogfmtRecord): string {
  const fields = Object.entries(record).filter(
    ([key]) => !kPrefixKeys.has(key),
  );
  let title: string | null = null;
  if (record.kind === 'reply' && record.group !== undefined) {
    title = `[${record.cmd} ${record.group}]`;
  } else if (record.event === 'header' || record.event === 'result') {
    title = `[${record.module} ${record.event}]`;
  }
  if (title === null) {
    const head =
      record.kind === 'reply'
        ? `reply ${record.id} ${record.cmd}`
        : [record.level, record.module, record.event]
            .filter((part) => part !== undefined)
            .join(' ');
    const rest =
      fields.length > 0 ? '  ' + formatLine(Object.fromEntries(fields)) : '';
    return `${head}${rest}\n`;
  }
  if (record.module === 'bench' && record.event === 'result') {
    fields.push(...benchFigures(record));
  }
  const width = Math.max(...fields.map(([key]) => key.length));
  return (
    `${title}\n` +
    fields.map(([key, value]) => `  ${key.padEnd(width)}  ${value}\n`).join('')
  );
}
