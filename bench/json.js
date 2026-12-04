// JSON round trip: build a nested document, stringify, parse, and walk it.
function build(depth, width, seed) {
  if (depth === 0) return seed % 3 === 0 ? "s" + seed : seed % 3 === 1 ? seed / 7 : seed % 2 === 0;
  const o = { id: seed, name: "node" + seed, tags: [] };
  for (let i = 0; i < width; i++) { o.tags.push(i * 1.5); o["k" + i] = build(depth - 1, width, seed * 31 + i); }
  return o;
}
function count(v) { if (typeof v !== "object" || v === null) return 1; let n = 1; for (const k of Object.keys(v)) n += count(v[k]); return n; }
const doc = build(5, 5, 1);
let total = 0, len = 0;
for (let r = 0; r < 20; r++) { const text = JSON.stringify(doc); len = text.length; total += count(JSON.parse(text)); }
console.log(len, total);
