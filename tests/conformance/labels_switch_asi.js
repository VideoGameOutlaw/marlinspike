// labelled break/continue, switch, and automatic semicolon insertion
let out = [];
outer: for (let i = 0; i < 4; i++) {
  inner: for (let j = 0; j < 4; j++) {
    if (j === 2) continue outer;
    if (i === 3) break outer;
    out.push(`${i}${j}`);
  }
}
console.log(out.join(","));
block: { out = "in block"; break block; out = "unreachable"; }
console.log(out);
function sw(x) {
  switch (x) {
    case 1: return "one";
    case "1": return "string one";
    case 2:
    case 3: { let y = x * 10; return "two-three " + y; }
    default: return "other";
    case 4: return "four";
  }
}
console.log([1, "1", 2, 3, 4, 5].map(sw));
let fall = [];
switch (2) { case 1: fall.push(1); case 2: fall.push(2); case 3: fall.push(3); break; case 4: fall.push(4); }
console.log(fall);
let a = 1
let b = a
++b
console.log(a, b)
function asiReturn() {
  return
  42
}
console.log(asiReturn())
const c = 3
const d = [1, 2]
;[a, b] = d
console.log(a, b, c)
let i = 0
do i++
while (i < 3)
console.log(i)
const obj = { x: 1,
  y: 2 }
console.log(obj.x
  + obj.y)
