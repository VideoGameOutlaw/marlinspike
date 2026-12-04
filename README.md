# Marlinspike

Marlinspike is a JavaScript engine written in plain C11 with no dependencies: a lexer, parser and scope resolver, a compiler to register bytecode, an interpreter with hidden classes and inline caches, NaN-boxed values, exact number formatting, a precise garbage collector, and the built-ins most programs use.

**[Open the live demo](https://videogameoutlaw.github.io/marlinspike/)** — the same C code compiled to WebAssembly, with tokens, syntax tree, bytecode, a step-by-step register view and the hidden-class graph.

![The Marlinspike pipeline from lexer to interpreter](docs/hero.svg)

> Built by Claude Opus 5.5, published as an experiment.

## Features

- **Language:** `let`/`const` with the temporal dead zone, arrow functions, closures with per-iteration loop bindings, default, rest and spread parameters, array and object destructuring (including in parameters and assignments), template literals, classes with `extends`, `super` calls and `super.method()`, getters and setters, static methods, `for-of` over the iterator protocol with `return()` on early exit, `for-in`, generators (`yield`, `yield*`, `return()`, `throw()`), `async`/`await`, labelled `break` and `continue`, `switch`, `try`/`catch`/`finally` with correct completion values, optional chaining, `??` and logical assignment, `typeof`, `instanceof`, `in`, and automatic semicolon insertion including the restricted productions.
- **Semantics:** abstract and strict equality with the real coercion rules, `ToPrimitive` through `Symbol.toPrimitive`, `valueOf` and `toString`, property order (integer keys ascending, then insertion order), UTF-16 strings in which `"😀".length` is 2 while iteration yields code points.
- **Numbers:** shortest round-trip number printing (Burger-Dybvig over bignums) and correctly rounded parsing, matching V8's output exactly; `toFixed` and `toString(radix)` follow V8.
- **Built-ins:** `Object` (keys, values, entries, assign, create, defineProperty, getPrototypeOf, setPrototypeOf, freeze, fromEntries, getOwnPropertyDescriptor), `Function.prototype.call/apply/bind`, `Array` (push, pop, shift, unshift, slice, splice, map, filter, reduce, reduceRight, a stable `sort`, indexOf, includes, join, forEach, find, findIndex, flat, flatMap, fill, at and more), `String` methods, `Math`, `JSON.parse` (with a reviver) and `JSON.stringify` (with a replacer function or key list and an indent), `console.log` with `util.format` specifiers, `Error` types, `Map` and `Set` with insertion order, `Symbol`, `Promise` (then, catch, finally, resolve, reject, all, allSettled, race) with a microtask queue, and `Reflect` basics.
- **Engine:** hidden classes with transition trees, monomorphic and polymorphic inline caches for loads and stores (including prototype-chain hits and property-adding transitions), a precise mark-sweep collector with a stress mode, and `console.log` formatting that follows Node's `util.inspect`.
- **Tools:** `run`, a REPL, `--dump-bytecode`, `--ic-stats`, `--gc-stress`, `--no-ic`, `--tokens` and `--ast` (JSON).

## Quick start

```
make                               # builds build/marlinspike with cc; any C11 compiler works
build/marlinspike run program.js   # or: build/marlinspike program.js
build/marlinspike -e 'console.log([3, 1, 2].sort(), 0.1 + 0.2)'
build/marlinspike repl             # also: no arguments
build/marlinspike --dump-bytecode --ic-stats program.js
make test                          # conformance suite
```

```
$ build/marlinspike --dump-bytecode -e 'function add(a, b) { return a + b } console.log(add(1, 2))'
function <anonymous> (line 1): 0 params, 10 registers, 0 upvalues, this in r0
  0  [1]  CLOSURE r1, <fn add>
  3  [1]  DEFGLOBAL 'add', r1, 1
  7  [1]  GETGLOBAL r3, 'console', ic0
  11  [1]  GETPROP r2, r3, 'log', ic1
  ...
  28  [1]  CALL r4, r5, r6, r7, 2, 'add'
  35  [1]  CALL r1, r2, r3, r4, 1, 'console.log'
```

## How it works

The full design is in [docs/DESIGN.md](docs/DESIGN.md); the short version:

**Front end.** The lexer produces tokens that remember whether a line break preceded them, which is all automatic semicolon insertion needs. The recursive-descent parser finds arrow functions by looking ahead to the matching `)` and handles destructuring assignment with a cover grammar. A resolver pass then hoists declarations, links every identifier to its binding and marks bindings that inner functions capture.

**Bytecode.** The compiler targets a register machine: parameters, `this`, locals and a stack of temporaries share a frame window on a fixed VM stack. Captured variables live in heap cells that closures share; a `for (let ...)` loop moves captured loop variables into fresh cells each iteration. `finally` blocks are compiled once and entered with a completion kind (normal, throw, return, or "break to label n"), so `return` inside `try` and labelled jumps out of nested `finally` blocks run every handler in order. Generators keep their registers in the heap between resumptions, and `return()` resumes them with an uncatchable signal that only `finally` handlers see. `async` functions are generators driven by promise callbacks.

**Values and objects.** Values are NaN-boxed 64-bit words. Every object points to a hidden class; shapes form a transition tree rooted at the prototype, so equal shapes imply equal keys, slots and prototype. Each property access site caches up to four shapes; prototype-chain entries are checked against an epoch that any change to a prototype object increments. Big or deleted-from objects switch to private dictionary shapes, which caches skip.

**Collector.** Allocation only requests a collection; the interpreter collects at instruction boundaries, where every live value is reachable from the VM stack, the heap or a small explicit root stack that native code uses while it calls back into JavaScript. `--gc-stress` collects after every allocation and poisons freed memory, which turns any missing root into a visible failure.

**Number formatting.** `numconv.c` prints the shortest digit string that reads back to the same double and parses decimal strings with one correctly rounded division of big integers, using no libc formatting or libm, so output is identical on every platform and in WebAssembly.

**Browser page.** The engine itself is compiled to WebAssembly with `clang --target=wasm32 -nostdlib` (the `@yowasp/clang` npm package, so no system toolchain is needed). `src/plat_wasm.c` supplies the small C library it needs: an allocator over `memory.grow`, memory and string functions, and math routines. The page sends the source to the module and gets back tokens, the syntax tree, the bytecode and a per-instruction trace with registers and shape counts, all produced by the engine. The step view is a recording of a real run (up to 4,000 instructions), not a re-execution.

## Testing

| Check | Command | Result on this machine |
|---|---|---|
| Conformance suite (24 feature files, expected output and exit status generated once by Node 22 and checked in) | `sh tests/run.sh build/marlinspike` | 24 / 24 pass |
| Same suite with GC at every allocation | `sh tests/run.sh build/marlinspike --gc-stress` | 24 / 24 pass |
| Same, built with AddressSanitizer + UndefinedBehaviorSanitizer, normal and GC stress | `make sanitize` (needs clang) | 24 / 24 pass, no reports |
| Same suite with inline caches off | `sh tests/run.sh build/marlinspike --no-ic` | 24 / 24 pass |
| Differential fuzzing against Node 22 | `node tests/fuzz/fuzz.mjs build/marlinspike 1 5000` | 5,000 programs, 0 mismatches |
| Fuzzing a sanitizer build with GC at every allocation | `node tests/fuzz/fuzz.mjs build/marlinspike 7001 300 --gc-stress` | 300 programs, 0 mismatches (this run found two zero-length `memcpy` calls on null pointers, now fixed) |
| Planted bugs (8 deliberate bugs, applied one at a time) | `sh tools/planted.sh` | 8 / 8 caught |
| Page, at 375 px and 1024 px and with Verdana fonts (Playwright, by role and name) | `cd web && npm ci && npm run build && npx playwright test` | 3 / 3 pass |

The fuzzer (`tests/fuzz/gen.mjs`) builds programs from a seed: expressions over numbers, strings, `null`, `undefined`, arrays and objects with `valueOf`/`toString`, combined with every binary operator; closures created in loops; `try`/`catch`/`finally` with returns; generators that return early; classes with `super`; object rest destructuring; array methods; number formatting through `String`, `toFixed`, `toString(2)` and `JSON.stringify`; and labelled loops. Each program prints with `console.log`, and the output and exit status of Marlinspike must equal Node's byte for byte.

Tests that end in an uncaught error (`tests/conformance/*.status`) compare standard output and the exit status with Node's, and standard error with the engine's own wording, since Node's stack traces are not reproduced. As in Node, an uncaught exception ends the program at once, without running promise jobs that are still queued, and exits with status 1; an unhandled rejection is reported after the queue drains, also with status 1.

The planted bugs are: postfix `++` accepted after a line break (an ASI rule), inline caches not invalidated when a prototype changes, the GC not marking the native root stack, `-0` printed as `0`, the exponent-notation threshold moved from 21 to 20, an unstable sort, the TDZ check removed, and `null == 0` made true.

## Measured results

All numbers were measured on the machine that built this repository (a busy x86-64 Mac), best of three wall-clock runs including process start-up, with `sh bench/run.sh build/marlinspike`. Node runs with `--jitless`, which keeps its interpreter (Ignition) and disables its compilers; with the JIT, Node is far faster on all of these.

| Kernel | What it exercises | Marlinspike | node --jitless | Ratio |
|---|---|---:|---:|---:|
| deltablue | constraint solver: objects, arrays, class methods | 191 ms | 196 ms | 0.97x |
| json | build a nested document, `JSON.stringify`, `JSON.parse`, walk it (20 rounds) | 360 ms | 212 ms | 1.70x |
| nbody | five-body simulation, floating point and property access (100,000 steps) | 1720 ms | 878 ms | 1.96x |
| richards | task scheduler: method calls, polymorphic receivers, queues (10 rounds) | 1630 ms | 932 ms | 1.75x |
| startup | an empty file | 75 ms | 135 ms | 0.56x |

Both engines print identical results for every kernel (the runner checks).

On this machine any process, even an empty C `main`, takes about 70 ms to start, so the start-up row is mostly operating system overhead.

Inline caches on the Richards kernel (`--ic-stats`): 27,969,485 hits and 236 misses at 128 sites (99 monomorphic, 29 polymorphic). Turning them off with `--no-ic` gives the same output and takes richards from 1762 ms to 2152 ms and nbody from 1916 ms to 2294 ms (single runs).

The WebAssembly build of the engine is 274,817 bytes (uncompressed); the engine is about 12,900 lines of C in 30 files.

## Limitations

- No regular expressions (`/` is always division), no `Date` beyond `Date.now()`, no BigInt, typed arrays, `Proxy`, `WeakMap`, modules, `eval`/`Function` from strings, tagged templates, class fields, `new.target`, async generators or `for await`.
- All code runs with strict-mode semantics for `this` (plain calls get `undefined`), while assignments that fail are silently ignored as in sloppy mode; `Symbol.hasInstance` exists but `instanceof` does not consult it. Block-level function declarations are block scoped only.
- `arguments` is a plain array. Arrays are dense: assigning far past the end (more than 16 million holes) throws a `RangeError`. `Object.freeze` does not freeze array elements.
- `yield*` does not forward `throw()` and `return()` to the inner iterator, and an iterator is not closed when its `next()` itself throws during destructuring.
- Error objects have no `stack`, and messages match V8 for common cases (`x is not a function`, `Cannot read properties of undefined (reading 'x')`, TDZ, constant assignment) but not all. `console.log` of an `Error` prints `Name: message` without a stack trace.
- `console.log` follows Node's layout rules (line width 80, depth 2, array grouping) but not every special case (no colours, typed objects, getters' values, or more than one circular reference marker); the `%o` specifier prints like `%O`, without hidden properties. `Number.prototype.toPrecision` and `toExponential` are missing.
- Recursion is limited to 900 nested calls because each JavaScript call is a C call. Source nested deeper than 1,000 levels (about 500 nested brackets, or a chain of 1,000 operators or property accesses) is rejected with a `RangeError` before it runs, so the recursive parser, resolver and compiler cannot overflow the C stack; Node accepts a few thousand levels.
- Atoms (interned property names) and shapes are never freed, so programs that create millions of distinct property names grow without bound. Deleted `Map` entries keep their slot until `clear()`.
- The interpreter is a plain `switch` loop with all numbers as doubles and no superinstructions; it matches Node's interpreter on the constraint solver and is 1.7 to 2 times slower on the other kernels (see the table). There is no JIT.
- In the WebAssembly build, `Math.sin`, `exp`, `log`, `pow` with non-integer exponents and similar functions come from `plat_wasm.c` and may differ from the native build in the last bit.

## License

MIT, see [LICENSE](LICENSE).
