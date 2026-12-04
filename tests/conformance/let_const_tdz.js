// let/const, block scope, TDZ and per-iteration bindings
try { console.log(a); } catch (e) { console.log(e.constructor.name, e.message); }
let a = 1;
{ let a = 2; console.log(a); }
console.log(a);
const fns = [];
for (let i = 0; i < 3; i++) fns.push(() => i);
console.log(fns.map(f => f()));
var vfns = [];
for (var j = 0; j < 3; j++) vfns.push(() => j);
console.log(vfns.map(f => f()));
const c = 5;
try { c = 6; } catch (e) { console.log(e.constructor.name, e.message); }
function tdz() { try { return x; } catch (e) { return e.message; } let x = 1; }
console.log(tdz());
function hoisted() { return inner(); function inner() { return "inner" + later; } }
var later = "!";
console.log(hoisted());
let s = 0;
for (const v of [1, 2, 3]) { s += v; }
console.log(s);
{ function blockFn() { return 7; } console.log(blockFn()); }
console.log(typeof undeclaredThing, typeof a, typeof null, typeof function () {}, typeof Symbol());
