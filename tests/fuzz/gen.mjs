// Deterministic random JavaScript program generator for differential testing.
// Every program prints with console.log; outputs are compared with Node.
// Each random draw is taken into its own variable before use, so the
// sequence never depends on evaluation order.

export function makeRng(seed) {
  let s = seed >>> 0;
  const next = () => {
    s = (s + 0x6d2b79f5) >>> 0;
    let t = s;
    t = Math.imul(t ^ (t >>> 15), t | 1);
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
  const int = n => Math.floor(next() * n);
  const pick = a => a[int(a.length)];
  return { next, int, pick };
}

const NUMS = ['0', '-0', '1', '-1', '2', '3', '7', '10', '255', '0.1', '0.2', '0.5', '1.5', '-2.5', '1e21', '1e-7',
  '123.456', '2**53', '1/3', 'NaN', 'Infinity', '-Infinity', '4294967296', '0.000001', '9.995', '1e300'];
const STRS = ["''", "'0'", "'1'", "' 1 '", "'abc'", "'12px'", "'0x1f'", "'1e3'", "'-0'", "'true'", "'😀'", "'a😀b'", "'\\n'"];
const ATOMS = ['true', 'false', 'null', 'undefined', '[]', '[2]', '[1, 2]', '{}', '({ valueOf() { return 5; } })',
  '({ toString() { return "7"; } })', '[0]', "['']"];
const BIN = ['+', '-', '*', '/', '%', '==', '!=', '===', '!==', '<', '>', '<=', '>=', '&', '|', '^', '<<', '>>', '>>>', '&&', '||', '??'];

export function generate(seed) {
  const r = makeRng(seed);
  const vars = ['v0', 'v1', 'v2', 'v3'];
  const out = [];
  const line = s => out.push(s);

  function leaf() {
    const k = r.int(10);
    if (k < 4) return r.pick(NUMS);
    if (k < 6) return r.pick(STRS);
    if (k < 8) return r.pick(vars);
    return r.pick(ATOMS);
  }
  function expr(d) {
    if (d <= 0) return leaf();
    const k = r.int(14);
    if (k < 5) {
      const op = r.pick(BIN);
      const a = expr(d - 1);
      const b = expr(d - 1);
      return `(${a} ${op} ${b})`;
    }
    if (k === 5) {
      const op = r.pick(['-', '+', '!', '~', 'typeof', 'void']);
      const a = expr(d - 1);
      return `(${op} ${a})`;
    }
    if (k === 6) {
      const c = expr(d - 1), a = expr(d - 1), b = expr(d - 1);
      return `(${c} ? ${a} : ${b})`;
    }
    if (k === 7) {
      const base = r.int(7) - 3, e = r.int(4);
      return `((${base}) ** ${e})`;
    }
    if (k === 8) {
      const a = expr(d - 1);
      return `\`<${'${'}${a}}>\``;
    }
    if (k === 9) {
      const a = expr(d - 1);
      const m = r.pick(['String', 'Number', 'Boolean', 'isNaN', 'parseInt', 'parseFloat', 'Math.floor', 'Math.round', 'Math.abs', 'Math.trunc', 'Math.sign']);
      return `${m}(${a})`;
    }
    if (k === 10) {
      const a = expr(d - 1), b = expr(d - 1);
      return `[${a}, ${b}].indexOf(${b})`;
    }
    if (k === 11) return `f${r.int(3)}(${expr(d - 1)})`;
    if (k === 12) {
      const a = expr(d - 1);
      return `String(${a}).length`;
    }
    return leaf();
  }
  function show(e) {
    return `try { console.log(${e}); } catch (e) { console.log('E', e.constructor.name); }`;
  }

  line('"use strict";');
  for (const v of vars) line(`let ${v} = ${expr(1)};`);
  line('function f0(x) { return x + 1; }');
  line('function f1(x, y = 2) { return [x, y].join(":"); }');
  line('const f2 = (x) => typeof x === "number" ? x * 2 : String(x).toUpperCase();');
  const n = 8 + r.int(10);
  for (let i = 0; i < n; i++) {
    const kind = r.int(12);
    if (kind < 4) {
      line(show(expr(1 + r.int(3))));
    } else if (kind === 4) {
      const v = r.pick(vars), e = expr(2);
      line(`try { ${v} = ${e}; console.log(typeof ${v}); } catch (e) { console.log('E', e.constructor.name); }`);
    } else if (kind === 5) {
      const len = 1 + r.int(6);
      const items = [];
      for (let j = 0; j < len; j++) { const it = r.int(100) - 50; items.push(String(it)); }
      const m = r.pick(['map(x => x * 2 + 1)', 'filter(x => x % 3 !== 0)', 'sort((a, b) => a - b)', 'sort()', 'reverse()',
        'slice(1, -1)', 'map(String).join("|")', 'reduce((a, b) => a + b, 0)', 'findIndex(x => x > 10)', 'includes(7)',
        'flatMap(x => [x, -x]).length', 'some(x => x < 0)', 'every(x => x < 40)', 'concat([0.5]).indexOf(0.5)']);
      line(show(`[${items.join(', ')}].${m}`));
    } else if (kind === 6) {
      const x = r.pick(['0.1 + 0.2', '1 / 3', '123.456', '-1.005', '1e21', '2.5', '1234.5678', '0.000001234', '5e-7', '(2 ** 53) + 2', '100 / 7', '-0']);
      const fmt = r.pick(['String(X)', 'X.toFixed(2)', 'X.toFixed(0)', 'JSON.stringify([X])', '`${X}`', 'X.toString(16)', 'X.toString(2).length', 'Number(String(X)) === X', 'parseFloat(X.toFixed(3))']);
      line(show(fmt.replace(/X/g, `(${x})`)));
    } else if (kind === 7) {
      const k = 1 + r.int(5), stop = r.int(6);
      line(`{ function* g() { for (let i = 0; i < ${k}; i++) { if (i === ${stop}) return 'r' + i; yield i * i; } return 'done'; }`);
      line(`  const it = g(); const seen = []; let s; while (!(s = it.next()).done) seen.push(s.value); console.log(seen, s.value, [...g()].length); }`);
    } else if (kind === 8) {
      const th = r.int(4);
      line(`{ const log = []; function t(n) { try { if (n === ${th}) throw new RangeError('r' + n); if (n === 2) return 'ret'; log.push('body' + n); } catch (e) { log.push(e.name); return 'caught'; } finally { log.push('fin' + n); } return 'end'; }`);
      line(`  console.log([0, 1, 2, 3].map(t).join(), log.join()); }`);
    } else if (kind === 9) {
      const k = 2 + r.int(4);
      line(`{ const fns = []; for (let i = 0; i < ${k}; i++) { let j = i * ${r.int(5) + 1}; fns.push(() => i + j++); } console.log(fns.map(f => f()).join(), fns.map(f => f()).join()); }`);
    } else if (kind === 10) {
      const a = expr(1), b = expr(1);
      line(`{ class P { constructor(a) { this.a = a; } get g() { return typeof this.a; } m() { return 'P'; } }`);
      line(`  class Q extends P { m() { return super.m() + 'Q' + String(this.a).length; } }`);
      line(`  const q = new Q(${a}); const { a: aa, ...rest } = { a: ${b}, z: 1 }; console.log(q.m(), q.g, q instanceof P, typeof aa, Object.keys(rest)); }`);
    } else {
      const lim = 2 + r.int(4);
      line(`{ let out = ''; outer: for (let i = 0; i < ${lim}; i++) { for (let j = 0; j < ${lim}; j++) { if (j > i) continue outer; if (i + j > ${lim}) break outer; out += i + '' + j + ','; } } console.log(out); }`);
    }
  }
  return out.join('\n') + '\n';
}
