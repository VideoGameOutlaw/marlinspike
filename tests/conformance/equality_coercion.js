// abstract vs strict equality, ToPrimitive, ToNumber and ToString rules
const vals = [0, -0, 1, "", "0", "1", " 1 ", "a", null, undefined, true, false, NaN, [], [0], [1, 2], {}, "true"];
const rows = [];
for (const a of vals) { let r = ""; for (const b of vals) r += (a == b ? "1" : "0"); rows.push(r); }
console.log(rows.join("\n"));
console.log(null == 0, null >= 0, undefined == null, NaN != NaN, [] + [], [] + {}, 1 + "2", "3" * "4", true + 1);
console.log("5" - 2, "5" + 2, +"", +" 12 ", +"0x1f", +"1e3", +"12px", -"3", +[], +[5], +{}, +null, +undefined);
console.log("b" > "a", "B" > "a", "10" < "9", 10 < "9", "abc" < "abd", null < 1, undefined < 1);
const obj = { valueOf() { return 42; }, toString() { return "str"; } };
console.log(obj + 1, `${obj}`, obj * 2, String(obj), obj == 42, obj === 42);
console.log([1, [2, [3]]] + "", String([null, undefined, 1]), [] == false, [0] == false, "" == 0);
console.log(1 === 1.0, "a" === "a", {} === {}, NaN === NaN, Object.is(NaN, NaN), Object.is(0, -0));
console.log(typeof (1 / 0), 1 / 0, -1 / 0, 0 / 0, 5 % 3, -5 % 3, 5.5 % 2, 2 ** 10, (-8) % 3, 7 % -3);
console.log(1 << 31, 1 << 32, -1 >>> 0, -1 >> 28, 5 & 3, 5 | 3, 5 ^ 3, ~5, 2 ** 31 | 0, 4294967297 | 0);
console.log(!!"", !!"0", !![], !!NaN, !!-0, !!{}, null ?? "d", 0 ?? "d", 0 || "d", 1 && "y");
console.log("x" in { x: 1 }, 0 in [5], 2 in [5], "length" in []);
