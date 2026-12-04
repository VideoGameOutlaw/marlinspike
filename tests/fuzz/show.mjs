// Print the program for one seed: node show.mjs SEED
import { generate } from './gen.mjs';
process.stdout.write(generate(Number(process.argv[2] || 1)));
