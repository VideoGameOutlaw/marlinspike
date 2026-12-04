// Lexer corners: numbers followed by a member dot, sloppy-mode legacy octal
// literals and escapes, Unicode escapes in names, and U+2028/U+2029 as line
// terminators between tokens.
console.log(5..toString(), 1.5.toFixed(1), 2.e1, 010, 0777, 08, 019, 00, 1e+2, 2E-1, .5, 0b101, 0o17, 0x1f, 1_000.5);
console.log("\103\101\124", "\0", "\08".length, "\8\9", "\377".charCodeAt(0), "\400".length, "\1234".length);
var abc = "escaped name", d\u{65}f = 4;
console.log(abc, def, \u{61}bc === abc);
const o = { b: 1, "b": 2 };
console.log(o, o.b);
var a = 1 console.log("after U+2028", a) var b = 2 // comment ends at U+2028 console.log("after U+2029", b)
console.log(" ".length, JSON.stringify(" "));
var ℮x = "non-ASCII name";
console.log(℮x);
