// Build web/dist: copy the static files and compile the engine to wasm.
import { cpSync, mkdirSync, rmSync } from 'node:fs';
import { join, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';
import { execFileSync } from 'node:child_process';
const web = join(dirname(fileURLToPath(import.meta.url)), '..');
const dist = join(web, 'dist');
rmSync(dist, { recursive: true, force: true });
mkdirSync(dist, { recursive: true });
cpSync(join(web, 'src'), dist, { recursive: true });
execFileSync(process.execPath, [join(web, 'scripts', 'build-wasm.mjs'), join(dist, 'marlinspike.wasm')], { stdio: 'inherit' });
