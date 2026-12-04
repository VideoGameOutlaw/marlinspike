// Compile the engine to WebAssembly with clang --target=wasm32 and no C
// library (src/plat_wasm.c supplies the pieces it needs). Uses the
// @yowasp/clang package, so no system toolchain is required.
import { runClang } from '@yowasp/clang';
import { readFileSync, readdirSync, writeFileSync, mkdirSync } from 'node:fs';
import { join, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const src = join(here, '..', '..', 'src');
const out = process.argv[2] || join(here, '..', 'dist', 'marlinspike.wasm');
const skip = new Set(['main.c', 'plat_native.c']);
const files = {};
const names = [];
for (const f of readdirSync(src)) {
  if (!f.endsWith('.c') && !f.endsWith('.h')) continue;
  files[f] = readFileSync(join(src, f), 'utf8');
  if (f.endsWith('.c') && !skip.has(f)) names.push(f);
}
names.sort();
const args = ['clang', '--target=wasm32', '-nostdlib', '-O2', '-std=c11', '-ffp-contract=off', '-fno-builtin',
  '-fno-strict-aliasing', '-Wall', '-Wno-unused-function', '-Wl,--no-entry', '-Wl,-z,stack-size=8388608',
  '-Wl,--initial-memory=33554432', '-o', 'marlinspike.wasm', ...names];
const result = await runClang(args, files);
mkdirSync(dirname(out), { recursive: true });
writeFileSync(out, result['marlinspike.wasm']);
console.log(`wrote ${out} (${result['marlinspike.wasm'].length} bytes)`);
