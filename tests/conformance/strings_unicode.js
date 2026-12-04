// UTF-16 strings, surrogate pairs and common String methods
const s = "héllo 😀 wörld 𝄞";
console.log(s.length, s.charCodeAt(6), s.charCodeAt(7), s.codePointAt(6), [...s].length, Array.from(s)[6]);
console.log(s.toUpperCase(), s.slice(-7), s.substring(3, 1), s.indexOf("😀"), s.split(" "));
console.log("abc".padStart(6, "12"), "abc".padEnd(5), "  trim  ".trim() + "|", "x".repeat(3), "a-b-c".replaceAll("-", "+"));
console.log("Hello".at(-1), "Hello".startsWith("He"), "Hello".endsWith("lo"), "Hello".includes("ll"), "abc".concat(1, 2));
console.log("a,b,,c".split(","), "abc".split(""), "a b c".split(" ", 2), "test".replace("t", "$&$&"), "x".localeCompare("y"));
console.log(String.fromCharCode(72, 105), String.fromCodePoint(128512), "\u{1F600}" === "😀", "\x41B", 'it\'s', "tab\there");
console.log(`multi
line`, `nested ${`inner ${1 + 1}`}`, `${[1, 2]}`, `${{}}`, `${null} ${undefined}`);
console.log("abc"[1], "abc"[5], "abc".charAt(9) === "", "ß".toUpperCase(), "İ".length);
const lone = "\uD83D";
console.log(lone.length, JSON.stringify(lone), JSON.stringify("😀"), JSON.stringify(" \u0007"));
console.log("b,a,c".split(",").sort().join(""), "Zebra apple Mango".split(" ").sort());
