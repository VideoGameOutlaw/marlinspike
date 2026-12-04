// Map and Set keep insertion order; JSON round trips
const m = new Map();
m.set("b", 1).set("a", 2).set(1, "one").set(NaN, "nan").set(-0, "zero");
console.log([...m.keys()], m.get(NaN), m.get(0), m.size, m.has("a"));
m.delete("b"); m.set("b", 3);
console.log([...m.entries()].map(e => e.join("=")).join(" "));
const s = new Set([3, 1, 3, 2, 1]);
s.add(4); s.delete(1);
console.log([...s], s.size, s.has(2));
const seen = []; m.forEach((v, k) => seen.push(k)); console.log(seen.length);
const data = { name: "x", list: [1, 2.5, -0, 1e21, "q\"\\\n\t"], nested: { t: true, f: false, n: null }, u: undefined, fn() {} };
const text = JSON.stringify(data);
console.log(text);
console.log(JSON.stringify(JSON.parse(text)) === text);
console.log(JSON.stringify([undefined, function () {}, NaN, Infinity]), JSON.stringify({ a: [{}, []] }, null, 2));
console.log(JSON.stringify("\u0001"), JSON.parse('"\\u00e9\\n"'), JSON.parse(" [1, 2e3, -0.5, true, null] "));
console.log(JSON.stringify({ toJSON() { return { replaced: 1 }; } }), JSON.stringify(Object(5)));
try { JSON.parse("{bad"); } catch (e) { console.log(e.name); }
const circ = {}; circ.self = circ;
try { JSON.stringify(circ); } catch (e) { console.log(e.name); }
console.log(new Map([[{ k: 1 }, [1, 2]]]), new Set(["a", { b: 2 }]), new Map(), new Set());
