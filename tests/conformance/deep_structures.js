// Built-ins that walk nested arrays stop with a RangeError instead of
// overflowing the C stack.
let a = [];
for (let i = 0; i < 12000; i++) a = [a];
try { console.log(a.flat(Infinity).length); } catch (e) { console.log("flat:", e.name); }
const cyc = [1]; cyc.push(cyc);
try { console.log(cyc.flat(Infinity).length); } catch (e) { console.log("cycle:", e.name); }
console.log([1, [2, [3, [4]]]].flat(Infinity), [1, [2, [3]]].flat(), [[1], [[2]]].flat(2));
console.log(JSON.parse("[".repeat(3000) + "]".repeat(3000)).length);
let b = [1];
for (let i = 0; i < 500; i++) b = [b, 2];
console.log(String(b).length, b.join("-").length);
