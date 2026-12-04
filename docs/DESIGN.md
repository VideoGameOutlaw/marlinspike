# Marlinspike design notes

This document follows a program through the engine, then covers values,
objects, the collector and the test strategy. File names refer to `src/`.

## Pipeline

1. **Lexer** (`lexer.c`) turns UTF-8 source into an array of tokens. Each token
   records whether a line terminator came before it; that single bit is all
   automatic semicolon insertion needs. Identifiers are interned as atoms.
   Template literals are split at `${` and `}` with a stack of brace depths, so
   nested templates work without parser help. There are no regular expression
   literals, so `/` always means division.
2. **Parser** (`parser.c`, `parse_expr.c`) is recursive descent with precedence
   climbing for binary operators. Arrow functions are found by scanning ahead
   from `(` to the matching `)` and checking for `=>`. Destructuring
   assignment uses a cover grammar: the left side is parsed as an array or
   object literal and converted to a pattern when `=` follows. ASI is applied
   in `consume_semi` (before `}`, at end of input, or after a line break) and
   in the restricted productions: `return`, `break`, `continue`, `throw`,
   postfix `++`/`--`, `yield` and the `=>` of an arrow.
3. **Resolver** (`resolve.c`) walks the whole tree before any code is
   generated. It hoists `var` and function declarations, declares block-scoped
   names, links each identifier to its binding and marks a binding *captured*
   when an inner function uses it. Arrow functions mark the enclosing
   function's `this` as captured.
4. **Compiler** (`compiler.c`, `compile_expr.c`) emits register bytecode
   (`bytecode.h` lists every opcode and its operand kinds). Registers
   `0..n-1` hold the parameters, register `n` holds `this`, then come locals,
   which are never reused, and then a stack of expression temporaries.
   A captured binding lives in a heap `Cell` and its register holds the cell;
   closures copy cell pointers when they are created. `for (let ...)` loops
   copy each captured loop variable into a fresh cell at the end of every
   iteration, which gives each iteration its own binding. Every
   `let`/`const`/`class` read is guarded by `CHECKTDZ`, which throws when the
   register still holds the internal hole value.
5. **Interpreter** (`interp.c`) is a `switch` loop over `int32` code. Each
   JavaScript call is one C-level call of `interp` on a window of a fixed VM
   stack; recursion depth is capped at 900 calls.

`--dump-bytecode` prints the result of step 4; the page shows all of them.

### try/finally, break and return

`TRY` pushes a handler (target pc, register for the exception, and whether it
is a `finally` handler) onto a small per-frame stack and `ENDTRY n` pops. A
`finally` block is compiled once and entered with a *completion kind* in a
register: 0 normal, 1 throw, 2 return, 3+n "jump number n". A `break`,
`continue` or `return` that crosses a `finally` stores its kind, pops the
handlers it leaves, and jumps to the block; the block ends with a dispatch
that throws, returns, or performs jump n — compiled again from the context
outside the block, so nested `finally` blocks chain naturally. `for-of`
loops sit on the same stack: leaving one by `break` or `return` calls the
iterator's `return()`, and a `finally`-type handler around the body closes
the iterator when an exception passes through.

### Generators and async functions

A generator object (`gen.c`) owns a heap copy of its frame's registers and
handler stack. `next()` copies them onto the VM stack, runs the interpreter
from the saved pc, and `YIELD` copies them back. `gen.return(v)` resumes the
frame with a special *return signal* pending as an exception: `catch`
handlers ignore it and `finally` handlers run, so cleanup code executes
exactly as the specification requires. `yield*` is compiled to a loop over
`next()` (it does not forward `throw()` and `return()` to the inner
iterator).

An async function is a generator whose `AWAIT` instruction suspends the same
way. A driver resolves the awaited value to a promise and attaches native
fulfil/reject callbacks that resume the generator. Promises keep their
reactions in an array and settle through a microtask queue that runs after
the script finishes.

## Values

Values are NaN-boxed 64-bit words (`ms.h`). A double is stored as itself;
hardware only produces the NaNs `0x7FF8…` and `0xFFF8…`, so everything from
`0xFFF9…` up is free: `0xFFF9` holds `undefined`, `null`, booleans, the
internal hole and the exception sentinel, and `0xFFFA` holds a 48-bit
pointer. All numbers are doubles; there is no separate small-integer
representation.

Strings are arrays of UTF-16 code units, so `length` and `charCodeAt` count
units and `"😀".length` is 2. String iteration and `codePointAt` join
surrogate pairs. Property names are interned atoms compared by pointer.
Symbols are objects with a description; `Symbol.iterator`,
`Symbol.toStringTag` and a few others are predefined.

### Number to string and back (`numconv.c`)

Printing uses the Burger-Dybvig free-format algorithm over a small bignum:
it generates the shortest digit string that reads back as the same double,
with ties broken toward an even digit. The digits are laid out by the
ECMAScript `Number::toString` rules (plain notation for exponents up to 21,
`e+`/`e-` notation otherwise). `toFixed` computes the exact product of the
binary value and a power of ten and rounds half up, which is why
`(1.005).toFixed(2)` is `"1.00"` as in every engine.

Reading uses Clinger's fast path when there are at most 15 digits and the
power of ten is exactly representable. Otherwise the decimal value is turned
into a ratio of big integers, scaled so the quotient has 63 or 64 bits, and
divided bit by bit; the remainder becomes a sticky bit and the result is
rounded once, including into the subnormal range. Inputs are truncated to 780
significant digits plus a sticky bit, which is enough because a halfway point
between two doubles never needs more than 767 significant digits. Neither
direction uses libc formatting or libm, so results are the same on every
platform and in WebAssembly.

## Objects, hidden classes and inline caches (`object.c`)

Every object points to a *shape*. A shared shape is a node in a transition
tree: the root belongs to a prototype, and each child adds one key with its
attribute bits. Objects built by the same code therefore share shapes and
store the same key at the same slot index. Each shape builds its key table
lazily (with a hash index above eight keys). An object that grows past 64
properties, deletes a property or changes attributes moves to a private
*dictionary shape* that it owns and mutates. Arrays keep their indexed
elements in a separate dense vector with an internal hole marker.

Every `obj.name` site has an inline cache of up to four entries:

* a load entry is `(shape, slot)` for an own property, or
  `(shape, holder object, slot, epoch)` for a property found on the
  prototype chain;
* a store entry is `(shape, slot)` for an existing property or
  `(old shape, new shape, slot, epoch)` for adding one.

Because the prototype is part of the shape (each prototype has its own root),
a shape check also checks the prototype. Prototype-chain entries are only
valid while the global *prototype epoch* matches: any shape change on an
object that has ever been used as a prototype increments the epoch. After a
fifth shape the site is marked megamorphic and stops caching. Dictionary
shapes and accessor properties always take the slow path. `--ic-stats`
prints every site with its state and hit/miss counts and the overall hit
rate; `--no-ic` turns caching off for comparison.

## Garbage collector (`gc.c`)

The collector is a precise, non-moving mark-sweep collector with an explicit
mark stack. Allocation never collects: it only raises a request flag, and the
interpreter collects at the top of its dispatch loop, where every live value
is in a register on the VM stack, in a heap object, or in a declared root.
Roots are the VM stack below the stack pointer, the global and lexical
objects, intrinsic prototypes, the pending exception, the microtask queue,
compiled functions (their constants and inline-cache holders) and a root
stack that C code pushes to with `vm_root` when it keeps a value in a local
across a call back into JavaScript (for example `Array.prototype.map`
holding its result array while the callback runs).

Atoms, symbols and shapes are permanent: shapes are referenced by inline
caches and must never be reused at the same address. Dictionary shapes die
with their object. The heap threshold doubles the live size after each
collection, with an 8 MB floor.

`--gc-stress` makes every allocation request a collection, so the program
collects at every instruction boundary after an allocation. Freed objects
are then filled with a poison byte and kept in a quarantine instead of being
returned to `malloc`, so a missing root shows up as wrong output or a crash
rather than passing by luck. CI runs the conformance suite in this mode
both with and without AddressSanitizer and UndefinedBehaviorSanitizer.

## WebAssembly build

`web/scripts/build-wasm.mjs` compiles every source file except `main.c` and
`plat_native.c` with `clang --target=wasm32 -nostdlib`, using the
`@yowasp/clang` package (Clang and wasm-ld compiled to WebAssembly) so that no
system toolchain is needed. The engine reaches libc only through `plat.h`;
`plat_wasm.c` provides a segregated-fit allocator over `memory.grow`, the
memory and string helpers, and replacements for the libm functions. Those
use Cody-Waite range reduction and series evaluation and are accurate to
about 1e-15 relative error, but are not always correctly rounded, so
`Math.sin` and friends can differ from the native build in the last bit.
`wasm_api.c` exports `ms_buffer` and `ms_exec`, which return tokens, the
syntax tree, or a full run with a per-instruction trace (function, pc, line,
call depth, the first 24 registers and the current shape count), the
compiled functions and the shape tree, all as JSON.

## Testing

* `tests/conformance/` — fourteen feature files whose expected output was
  produced once by Node 22 and checked in, so CI needs no Node for them.
* `tests/fuzz/` — a seeded generator of random programs (coercions with every
  binary operator, closures in loops, exceptions with `finally`, generators,
  classes with `super` and destructuring, array methods, number formatting
  and labelled loops). Each random draw is stored in its own variable before
  use, so the program for a seed is the same everywhere. `fuzz.mjs` runs each
  program under Node and Marlinspike and compares the output byte for byte.
* `tools/planted.sh` — applies eight deliberate bugs one at a time to a copy
  of the sources and checks that the tests notice each one.
* `bench/` — four kernels and a start-up baseline, timed against
  `node --jitless`.
