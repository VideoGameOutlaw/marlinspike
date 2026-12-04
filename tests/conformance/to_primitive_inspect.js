// Conversions that consult Symbol.toPrimitive before valueOf/toString, and
// console.log of strings holding lone surrogates and C1 controls.
const hinted = { [Symbol.toPrimitive](hint) { return hint === "number" ? 7 : hint === "string" ? "S" : "D"; } };
console.log(+hinted, `${hinted}`, hinted + "", hinted * 2, hinted == "D", String(hinted), [hinted].join(), hinted < 8);
const both = { [Symbol.toPrimitive]() { return 1; }, valueOf() { return 2; }, toString() { return "3"; } };
console.log(both + 1, `${both}`, both * 10);
const skip = { [Symbol.toPrimitive]: undefined, valueOf() { return 5; } };
console.log(skip + 1);
for (const bad of [{ [Symbol.toPrimitive]: 1 }, { [Symbol.toPrimitive]() { return {}; } }]) {
  try { bad + 1; } catch (e) { console.log(e.name); }
}
console.log(["\ud83d", "x\ude00", "😀", "􏿿", "\x7f\x80\x9f\xa0", "ÿ"]);
console.log({ "\ud800": "\udc00" });
try { undefined[Symbol("key")] = 1; } catch (e) { console.log(e.message); }
