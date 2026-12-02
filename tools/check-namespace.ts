#!/usr/bin/env node

// Checks that every file-scope name core/yax86_core.h brings into a host's
// translation unit is in the project's namespace, as AGENTS.md's naming rule
// says it must be:
//
// - a function, type or const object is Y, its owner, then CamelCase;
// - an enum value is Y_, its owner, _, then ALL_CAPS;
// - a macro is Y_ then ALL_CAPS.
//
// YAX86_IMPLEMENTATION, which a host defines, and the include guards are not
// names the header gives a host: each decides what the header compiles to, so
// both keep the project's full name. YAX86_IMPLEMENTATION is not checked, and
// an include guard must be YAX86_ then ALL_CAPS. An include guard is a macro
// ending in _H that the bundle defines on the line after testing it with
// #ifndef; the suffix is what tells one from a default such as Y_HOT, which has
// the same shape.
//
// Names come from the compiler rather than from a grep: the top-level
// declarations in a clang AST dump of the bundle, and the macros it defines.
// A name's owner is the module directory of the file that defines it, read
// through the bundle's #line directives, so a name in the namespace of the
// wrong module fails as well as one in no namespace at all.
//
// Usage: tools/check-namespace.ts

import childProcess from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';

const ROOT = path.resolve(import.meta.dirname, '..');
const BUNDLE = 'core/yax86_core.h';
const CLANG = process.env.CLANG || 'clang';

interface OwnerRule {
  readonly camel: readonly string[];
  readonly caps: string;
}

// Every owner, with the words a CamelCase name in its namespace may begin with
// after the Y, and its spelling in an ALL_CAPS one.
const OWNERS = {
  BIOS: {camel: ['BIOS'], caps: 'BIOS'},
  CPU: {camel: ['CPU'], caps: 'CPU'},
  DMA: {camel: ['DMA'], caps: 'DMA'},
  FDC: {camel: ['FDC'], caps: 'FDC'},
  HDC: {camel: ['HDC'], caps: 'HDC'},
  Keyboard: {camel: ['Keyboard'], caps: 'KEYBOARD'},
  PIC: {camel: ['PIC'], caps: 'PIC'},
  PIT: {camel: ['PIT'], caps: 'PIT'},
  Platform: {camel: ['Platform'], caps: 'PLATFORM'},
  PPI: {camel: ['PPI'], caps: 'PPI'},
  Video: {camel: ['Video'], caps: 'VIDEO'},
  // Logger is the component's word for its state and config.
  Log: {camel: ['Logger', 'Log'], caps: 'LOG'},
  Logfmt: {camel: ['Logfmt'], caps: 'LOGFMT'},
  // C's v prefix for the va_list form of a function stays at the front.
  SNPrintF: {camel: ['SNPrintF', 'VSNPrintF'], caps: 'SNPRINTF'},
  StaticVector: {camel: ['StaticVector'], caps: 'STATIC_VECTOR'},
} as const satisfies Record<string, OwnerRule>;

type OwnerName = keyof typeof OWNERS;
type DeclarationKind = 'type' | 'function' | 'object' | 'enum';
type SymbolKind = DeclarationKind | 'macro' | 'guard';

interface SourceLocation {
  file: string | null;
  offset: number | undefined;
}

interface ClangLoc {
  file?: string;
  offset?: number;
  spellingLoc?: ClangLoc;
  expansionLoc?: ClangLoc;
}

interface ClangRange {
  begin?: ClangLoc;
  end?: ClangLoc;
}

interface ClangAstNode {
  kind?: string;
  name?: string;
  isImplicit?: boolean;
  loc?: ClangLoc;
  range?: ClangRange;
  inner?: ClangAstNode[];
}

interface Declaration {
  name: string;
  kind: DeclarationKind;
  owner: OwnerName;
  pasted: boolean;
}

// The owner of each module, keyed by its directory under core/src.
const MODULE_OWNERS: Record<string, OwnerName> = {
  bios: 'BIOS',
  cpu: 'CPU',
  dma: 'DMA',
  fdc: 'FDC',
  hdc: 'HDC',
  keyboard: 'Keyboard',
  pic: 'PIC',
  pit: 'PIT',
  platform: 'Platform',
  ppi: 'PPI',
  video: 'Video',
};

// util is a directory of unrelated pieces rather than a module, so each of its
// components is its own owner. common.h defines only macros, which need none.
const UTIL_OWNERS: Record<string, OwnerName> = {
  'log.c': 'Log',
  'log.h': 'Log',
  'logfmt.c': 'Logfmt',
  'logfmt.h': 'Logfmt',
  'snprintf.c': 'SNPrintF',
  'snprintf.h': 'SNPrintF',
  'static_vector.h': 'StaticVector',
};

function clang(args: string[], input?: string): string {
  const result = childProcess.spawnSync(CLANG, args, {
    cwd: ROOT,
    input,
    encoding: 'utf8',
    maxBuffer: 1 << 30,
  });
  if (result.error) {
    throw new Error(
      `Cannot run ${CLANG}, which this check needs for its AST dump: ` +
        result.error.message,
    );
  }
  if (result.status !== 0) {
    throw new Error(`${CLANG} ${args.join(' ')} failed:\n${result.stderr}`);
  }
  return result.stdout;
}

// clang's JSON reports physical locations, so the file a declaration came
// from is recovered from the #line directive preceding its offset. A location
// only names its file when that differs from the last one printed, so the
// walk has to visit every location in the order clang wrote them.
class LocationTracker {
  file: string | null = null;
  lineDirectives: Record<string, [number, string][]> = {};

  see(loc: ClangLoc | null | undefined): SourceLocation | null {
    if (!loc || typeof loc !== 'object') {
      return null;
    }
    if (loc.spellingLoc || loc.expansionLoc) {
      this.see(loc.spellingLoc);
      return this.see(loc.expansionLoc);
    }
    if (loc.file) {
      this.file = loc.file;
    }
    return {file: this.file, offset: loc.offset};
  }

  walk(node: unknown): void {
    if (Array.isArray(node)) {
      node.forEach((child) => this.walk(child));
      return;
    }
    if (!node || typeof node !== 'object') {
      return;
    }
    for (const [key, value] of Object.entries(node)) {
      if (key === 'loc') {
        this.see(value as ClangLoc | null | undefined);
      } else if (key === 'range' && value && typeof value === 'object') {
        const range = value as ClangRange;
        this.see(range.begin);
        this.see(range.end);
      } else if (typeof value === 'object') {
        this.walk(value);
      }
    }
  }

  // The file a location was written in, as its #line directive names it, or
  // null for a location outside the core: a system header, or the scratch
  // space clang spells a pasted token in.
  presumedFile(loc: SourceLocation | null): string | null {
    if (!loc || !loc.file || !loc.file.startsWith('core/')) {
      return null;
    }
    const {file, offset} = loc;
    if (!this.lineDirectives[file]) {
      const text = fs.readFileSync(path.join(ROOT, file), 'utf8');
      const directives: [number, string][] = [];
      const re = /^#line \d+ "([^"]+)"/gm;
      let match: RegExpExecArray | null;
      while ((match = re.exec(text))) {
        directives.push([match.index, match[1]]);
      }
      this.lineDirectives[file] = directives;
    }
    let presumed: string | null = null;
    for (const [directiveOffset, name] of this.lineDirectives[file]) {
      if (offset !== undefined && directiveOffset > offset) {
        break;
      }
      presumed = name;
    }
    return presumed;
  }
}

// The owner of a name defined in core/src/<dir>/<file>.
function ownerOf(presumedFile: string): OwnerName {
  const match = /^\.\/src\/([^/]+)\/([^/]+)$/.exec(presumedFile);
  if (!match) {
    throw new Error(`Not a core source file: ${presumedFile}`);
  }
  const [, dir, file] = match;
  const owner = dir === 'util' ? UTIL_OWNERS[file] : MODULE_OWNERS[dir];
  if (!owner) {
    throw new Error(`No owner for ${dir}/${file}`);
  }
  return owner;
}

// Every top-level name the bundle declares, once each, as {name, kind, owner,
// pasted}. kind is type, function, object or enum. pasted is set on a
// function whose name a macro pasted together, which is what
// Y_STATIC_VECTOR_TYPE does.
function collectDeclarations(): Declaration[] {
  const ast = JSON.parse(
    clang([
      '-std=c99',
      '-fsyntax-only',
      '-DYAX86_IMPLEMENTATION',
      '-Xclang',
      '-ast-dump=json',
      '-x',
      'c',
      BUNDLE,
    ]),
  ) as {inner: ClangAstNode[]};
  const tracker = new LocationTracker();
  const declarations = new Map<string, Declaration>();

  function add(
    name: string,
    kind: DeclarationKind,
    owner: OwnerName,
    pasted: boolean,
  ): void {
    const existing = declarations.get(name);
    if (existing && (existing.kind !== kind || existing.owner !== owner)) {
      throw new Error(
        `${name} is both a ${existing.kind} of ${existing.owner} and a ` +
          `${kind} of ${owner}`,
      );
    }
    declarations.set(name, {name, kind, owner, pasted});
  }

  for (const decl of ast.inner) {
    let loc: SourceLocation | null = null;
    let pasted = false;
    if (decl.loc) {
      if (decl.loc.spellingLoc) {
        pasted = tracker.presumedFile(tracker.see(decl.loc.spellingLoc)) === null;
        loc = tracker.see(decl.loc.expansionLoc);
      } else {
        loc = tracker.see(decl.loc);
      }
    }
    if (decl.range) {
      tracker.see(decl.range.begin);
      tracker.see(decl.range.end);
    }
    tracker.walk(decl.inner || []);

    const definedIn = tracker.presumedFile(loc);
    if (definedIn === null || decl.isImplicit) {
      continue;
    }
    const owner = ownerOf(definedIn);
    switch (decl.kind) {
      case 'TypedefDecl':
      case 'RecordDecl':
      case 'EnumDecl':
        if (decl.name) {
          add(decl.name, 'type', owner, false);
        }
        for (const constant of decl.inner || []) {
          if (constant.kind === 'EnumConstantDecl' && constant.name) {
            add(constant.name, 'enum', owner, false);
          }
        }
        break;
      case 'FunctionDecl':
        if (decl.name) {
          add(decl.name, 'function', owner, pasted);
        }
        break;
      case 'VarDecl':
        if (decl.name) {
          add(decl.name, 'object', owner, false);
        }
        break;
      default:
        throw new Error(`Unexpected top-level ${decl.kind} ${decl.name}`);
    }
  }
  return [...declarations.values()];
}

// The macros the bundle defines, less those its system headers do.
function collectMacros(): string[] {
  const defined = (text: string): Set<string> =>
    new Set(
      text
        .split('\n')
        .map((line) => /^#define (\w+)/.exec(line))
        .filter((match): match is RegExpExecArray => match !== null)
        .map((match) => match[1]),
    );
  const args = ['-std=c99', '-E', '-dM', '-DYAX86_IMPLEMENTATION', '-x', 'c'];
  const bundle = defined(clang([...args, BUNDLE]));
  const system = defined(
    clang(
      [...args, '-'],
      ['stdint.h', 'stdbool.h', 'stddef.h', 'stdarg.h']
        .map((header) => `#include <${header}>\n`)
        .join(''),
    ),
  );
  // YAX86_IMPLEMENTATION is defined on both command lines and so drops out
  // here, which is what it should do: the header defines it nowhere, and like
  // an include guard it selects what the header compiles to rather than being
  // a name the header hands the host. See "Naming" in AGENTS.md.
  return [...bundle].filter((name) => !system.has(name));
}

// Why a name breaks the rule for its kind and owner, or null if it does not.
// kind is type, function, object, enum, macro or guard; owner is ignored for
// the last two.
function ruleBroken(
  name: string,
  kind: SymbolKind,
  owner: OwnerName | null,
): string | null {
  if (kind === 'guard') {
    return /^YAX86_[A-Z0-9_]+$/.test(name)
      ? null
      : 'an include guard is YAX86_ then ALL_CAPS';
  }
  if (kind === 'macro') {
    return /^Y_[A-Z0-9_]+$/.test(name) ? null : 'a macro is Y_ then ALL_CAPS';
  }
  if (owner === null) {
    throw new Error(`Owner required for ${kind} ${name}`);
  }
  const {camel, caps} = OWNERS[owner];
  if (kind === 'enum') {
    return new RegExp(`^Y_${caps}_[A-Z0-9_]+$`).test(name)
      ? null
      : `an enum value of ${owner} is Y_${caps}_ then ALL_CAPS`;
  }
  return new RegExp(`^Y(${camel.join('|')})([A-Z0-9]|$)`).test(name)
    ? null
    : `a ${kind} of ${owner} is Y${owner} then CamelCase`;
}

// The macros the bundle uses as include guards.
function collectGuards(): Set<string> {
  const text = fs.readFileSync(path.join(ROOT, BUNDLE), 'utf8');
  const guards = new Set<string>();
  const re = /^#ifndef (\w+_H)\n#define \1$/gm;
  let match: RegExpExecArray | null;
  while ((match = re.exec(text))) {
    guards.add(match[1]);
  }
  return guards;
}

function main(): void {
  const failures: string[] = [];
  for (const {name, kind, owner} of collectDeclarations()) {
    const broken = ruleBroken(name, kind, owner);
    if (broken) {
      failures.push(`${kind} ${name}: ${broken}`);
    }
  }
  const guards = collectGuards();
  for (const name of collectMacros()) {
    const kind = guards.has(name) ? 'guard' : 'macro';
    const broken = ruleBroken(name, kind, null);
    if (broken) {
      failures.push(`${kind} ${name}: ${broken}`);
    }
  }
  if (failures.length > 0) {
    console.error(failures.join('\n'));
    console.error(
      `\n${failures.length} name(s) in ${BUNDLE} are outside the namespace. ` +
        'See "Naming" in AGENTS.md.',
    );
    process.exit(1);
  }
}

try {
  main();
} catch (e: unknown) {
  console.error(e instanceof Error ? e.message : String(e));
  process.exit(1);
}
