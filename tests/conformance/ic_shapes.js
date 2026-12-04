// hidden classes and inline caches must never change results
function P(x, y) { this.x = x; this.y = y; }
function getX(o) { return o.x; }
const objs = [];
for (let i = 0; i < 50; i++) objs.push(i % 2 ? new P(i, 0) : { y: 0, x: i });
let sum = 0; for (const o of objs) sum += getX(o);
console.log(sum);
const poly = [{ x: 1 }, { a: 0, x: 2 }, { b: 0, c: 0, x: 3 }, { d: 0, x: 4 }, { e: 0, x: 5 }, { f: 0, x: 6 }];
let t = 0; for (let r = 0; r < 10; r++) for (const o of poly) t += getX(o);
console.log(t);
class A { m() { return "A"; } }
class B extends A {}
class C extends B {}
const c = new C();
const calls = [];
for (let i = 0; i < 5; i++) {
  calls.push(c.m());
  if (i === 1) B.prototype.m = function () { return "B"; };
  if (i === 3) c.m = function () { return "own"; };
}
console.log(calls.join(","));
delete c.m;
console.log(c.m());
const proto = { v: 1 };
const kid = Object.create(proto);
const reads = [];
for (let i = 0; i < 4; i++) { reads.push(kid.v); if (i === 1) proto.v = 2; if (i === 2) Object.setPrototypeOf(kid, { v: 3 }); }
console.log(reads.join(","));
const grow = {}; for (let i = 0; i < 100; i++) grow["k" + i] = i;
console.log(Object.keys(grow).length, grow.k57, grow.k99);
function setY(o, v) { o.y = v; return o; }
console.log(setY({}, 1), setY({ y: 0 }, 2), setY(Object.freeze({ y: 5 }), 3));
const withSetter = { set y(v) { this.z = v * 2; } };
console.log(setY(Object.create(withSetter), 4).z);
