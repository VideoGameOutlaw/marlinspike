// generators, the iterator protocol, for-of and early exit
function* range(n) { for (let i = 0; i < n; i++) yield i; }
console.log([...range(5)]);
function* withReturn() { try { yield 1; yield 2; } finally { console.log("cleanup"); } }
for (const v of withReturn()) { console.log("got", v); break; }
const it = withReturn();
console.log(it.next(), it.return(7), it.next());
function* echo() { let x = 0; while (true) { x = yield x * 2; if (x === undefined) return "end"; } }
const e = echo();
console.log(e.next().value, e.next(5).value, e.next(10).value, e.next().value);
function* deleg() { yield* [1, 2]; const r = yield* range(2); yield "after"; }
console.log([...deleg()]);
const iterable = { from: 1, to: 4, [Symbol.iterator]() { let c = this.from, t = this.to; return { next: () => c <= t ? { value: c++, done: false } : { value: undefined, done: true }, return() { console.log("closed"); return { done: true }; } }; } };
console.log([...iterable]);
for (const v of iterable) { if (v === 2) break; }
const g2 = range(3);
console.log(g2[Symbol.iterator]() === g2, typeof g2.next);
function* thrower() { try { yield 1; } catch (err) { yield "caught " + err; } }
const t = thrower(); t.next(); console.log(t.throw("boom").value);
outer: for (const i of range(3)) { for (const j of range(3)) { if (j === 1) continue outer; if (i === 2) break outer; console.log(i, j); } }
