// destructuring in declarations, parameters and assignments
const [a, , b = 10, ...rest] = [1, 2, undefined, 4, 5];
console.log(a, b, rest);
const { x, y: { z = 3 } = {}, ...others } = { x: 1, p: 2, q: 3 };
console.log(x, z, others);
let m = 1, n = 2;
[m, n] = [n, m];
console.log(m, n);
function f({ name, tags: [first] = ["none"] }) { return name + ":" + first; }
console.log(f({ name: "a", tags: ["t1", "t2"] }), f({ name: "b" }));
const o = {};
({ a: o.first, b: o["second"] } = { a: 1, b: 2 });
console.log(o);
for (const [k, v] of new Map([["k1", 1], ["k2", 2]])) console.log(k, v);
const [p, q] = "hi";
console.log(p, q);
const { length } = "hello";
console.log(length);
function* nums() { yield 1; yield 2; yield 3; }
const [first, ...tail] = nums();
console.log(first, tail);
