// Differential fuzzing: run generated programs under Node and Marlinspike and
// compare their output. usage: node fuzz.mjs BINARY [first-seed] [count] [engine flags...]
import { generate } from './gen.mjs';
import { execFile } from 'node:child_process';
import { writeFileSync, mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

const [bin, firstArg = '1', countArg = '1000', ...flags] = process.argv.slice(2);
if (!bin) { console.error('usage: node fuzz.mjs BINARY [first-seed] [count]'); process.exit(2); }
const first = Number(firstArg), count = Number(countArg);
const dir = mkdtempSync(join(tmpdir(), 'ms-fuzz-'));
// stdout plus the exit status: a crash or sanitizer report after the last line
// of output must count as a mismatch too.
const run = (cmd, args) => new Promise(res => execFile(cmd, args, { timeout: 20000, maxBuffer: 1 << 24 },
  (err, stdout) => res(`${stdout}\n[exit ${err ? (err.code ?? err.signal) : 0}]`)));

let mismatches = 0, done = 0;
const failures = [];
async function one(seed) {
  const file = join(dir, `p${seed}.js`);
  writeFileSync(file, generate(seed));
  const [a, b] = await Promise.all([run(process.execPath, [file]), run(bin, [...flags, file])]);
  if (a !== b) { mismatches++; failures.push(seed); }
  done++;
}
const seeds = Array.from({ length: count }, (_, i) => first + i);
const workers = Array.from({ length: 2 }, async () => { while (seeds.length) await one(seeds.shift()); });
await Promise.all(workers);
rmSync(dir, { recursive: true, force: true });
console.log(`fuzz: ${done} programs, ${mismatches} mismatches${failures.length ? ' (seeds ' + failures.slice(0, 20).join(', ') + ')' : ''}`);
process.exit(mismatches ? 1 : 0);
