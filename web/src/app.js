// Page logic: run the wasm engine, then render its tokens, syntax tree,
// bytecode and recorded execution trace. Everything shown comes from the
// engine; the page does no JavaScript analysis of its own.
const EXAMPLES = {
  'Hidden classes': `function Point(x, y) {
  this.x = x;
  this.y = y;
}
const pts = [];
for (let i = 0; i < 3; i++) pts.push(new Point(i, i * 2));
const odd = { y: 1, x: 2 }; // same keys, other order: another shape
let sum = 0;
for (const p of [...pts, odd]) sum += p.x;
console.log(sum);`,
  'Closures': `function counter() {
  let n = 0;
  return () => ++n;
}
const a = counter(), b = counter();
a(); a();
console.log(a(), b());`,
  'Generators': `function* fib() {
  let [x, y] = [0, 1];
  while (true) { yield x; [x, y] = [y, x + y]; }
}
const out = [];
for (const v of fib()) { if (v > 50) break; out.push(v); }
console.log(out.join(" "));`,
  'Classes': `class Shape { area() { return 0; } toString() { return \`\${this.constructor.name}(\${this.area()})\`; } }
class Square extends Shape { constructor(s) { super(); this.s = s; } area() { return this.s ** 2; } }
class Circle extends Shape { constructor(r) { super(); this.r = r; } area() { return +(3.14159 * this.r ** 2).toFixed(2); } }
console.log([new Square(3), new Circle(1)].map(String).join(", "));`,
  'Numbers': `console.log(0.1 + 0.2, 1e21, 2 ** 53 + 1, 1 / 3);
console.log((1.005).toFixed(2), (255).toString(16), -0, [0.5, -0]);
console.log("😀".length, [..."😀"].length, "1" == 1, null == 0);`,
  'Exceptions': `function risky(n) {
  try {
    if (n % 2) throw new RangeError("odd " + n);
    return "even " + n;
  } finally {
    console.log("checked", n);
  }
}
for (const n of [2, 3]) {
  try { console.log(risky(n)); } catch (e) { console.log(e.name, e.message); }
}`,
};

const $ = id => document.getElementById(id);
const enc = new TextEncoder(), dec = new TextDecoder();
let wasm = null, mem = null, out = [];
let trace = null, step = 0;

async function load() {
  const { instance } = await WebAssembly.instantiateStreaming(fetch('marlinspike.wasm'), {
    env: {
      host_write: (fd, p, n) => out.push([fd, dec.decode(new Uint8Array(mem.buffer, p, n))]),
      host_now: () => performance.now(),
    },
  });
  wasm = instance.exports;
  mem = wasm.memory;
}

function exec(mode, src, limit = 0) {
  const bytes = enc.encode(src);
  const p = wasm.ms_buffer(bytes.length);
  new Uint8Array(mem.buffer, p, bytes.length).set(bytes);
  const r = wasm.ms_exec(mode, bytes.length, limit);
  const u8 = new Uint8Array(mem.buffer);
  let e = r;
  while (u8[e]) e++;
  return JSON.parse(dec.decode(u8.subarray(r, e)));
}

function el(tag, cls, text) {
  const e = document.createElement(tag);
  if (cls) e.className = cls;
  if (text !== undefined) e.textContent = text;
  return e;
}

function renderTokens(src, res) {
  const box = $('tokens');
  box.replaceChildren();
  const b = enc.encode(src);
  for (const t of res.tokens) {
    const s = el('span', `tok ${t.k}${t.nl ? ' nl' : ''}`, dec.decode(b.subarray(t.s, t.e)));
    s.title = `${t.k}, line ${t.l}${t.nl ? ', after a line break' : ''}`;
    box.append(s);
  }
  if (res.error) box.append(el('span', 'tok keyword', res.error));
}

function astNode(n, label) {
  if (!n || typeof n !== 'object') return el('div', '', String(n));
  const d = el('details');
  d.open = true;
  const sum = el('summary');
  if (label) sum.append(el('span', 'a', label + ': '));
  sum.append(el('span', 't', n.t));
  const extra = [n.op && `op ${n.op}`, n.name !== undefined && JSON.stringify(n.name), n.value, n.kind, n.fname && `function ${n.fname}`].filter(Boolean).join(' ');
  if (extra) sum.append(' ' + extra);
  d.append(sum);
  for (const k of ['params', 'kids', 'list', 'body']) {
    const v = n[k];
    if (Array.isArray(v)) v.forEach((c, i) => d.append(astNode(c, `${k}[${i}]`)));
    else if (v && typeof v === 'object') d.append(astNode(v, k));
  }
  return d;
}

function renderAst(res) {
  const box = $('ast');
  box.replaceChildren();
  if (res.error) box.append(el('div', '', res.error));
  else box.append(astNode(res.ast));
}

function renderOutput() {
  const box = $('output');
  box.replaceChildren();
  for (const [fd, text] of out) box.append(fd === 2 ? el('span', 'err', text) : document.createTextNode(text));
}

function drawShapes(limit) {
  const cv = $('shapes');
  const dpr = Math.min(2, window.devicePixelRatio || 1);
  const w = cv.clientWidth || 640, h = 260;
  cv.width = Math.round(w * dpr);
  cv.height = Math.round(h * dpr);
  const g = cv.getContext('2d');
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, w, h);
  // prototype/constructor links of every function are left out: they are
  // real hidden classes but they hide the interesting instance shapes
  const hidden = new Set();
  const all = trace ? trace.shapes : [];
  for (const s of all) if (s.key === 'prototype' || s.key === 'constructor' || hidden.has(s.parent)) hidden.add(s.id);
  const shapes = all.filter(s => s.id <= limit && !hidden.has(s.id));
  g.font = '12px ui-monospace, Menlo, Consolas, monospace';
  if (!shapes.length) {
    g.fillStyle = '#5d6874';
    g.fillText('No hidden classes created yet at this step.', 12, 24);
    return;
  }
  const byId = new Map(shapes.map(s => [s.id, { ...s, kids: [] }]));
  const roots = [];
  for (const s of byId.values()) {
    const p = byId.get(s.parent);
    if (p) p.kids.push(s); else roots.push(s);
  }
  const label = s => `+${s.key} #${s.id - trace.shapeBase}`;
  const colW = Math.min(Math.max(...shapes.map(s => g.measureText(label(s)).width)) + 40, (w - 20) / 3);
  let row = 0;
  const pos = new Map();
  const place = (s, depth) => {
    pos.set(s.id, { x: 14 + depth * colW, y: 22 + row * 24, tw: g.measureText(label(s)).width });
    if (!s.kids.length) row++;
    s.kids.sort((a, b) => a.id - b.id).forEach(k => place(k, depth + 1));
  };
  roots.sort((a, b) => a.id - b.id).forEach(r => place(r, 0));
  g.strokeStyle = '#b8925a';
  g.lineWidth = 2;
  for (const s of byId.values()) {
    const p = pos.get(s.parent), q = pos.get(s.id);
    if (p && q) {
      const sx = Math.min(p.x + 16 + p.tw, q.x - 4);
      g.beginPath(); g.moveTo(sx, p.y); g.bezierCurveTo(sx + 14, p.y, q.x - 14, q.y, q.x, q.y); g.stroke();
    }
  }
  for (const s of byId.values()) {
    const q = pos.get(s.id);
    if (q.y > h - 6) continue;
    const latest = s.id === Math.max(...shapes.map(x => x.id));
    g.fillStyle = latest ? '#b23a2b' : '#13263b';
    g.beginPath(); g.arc(q.x + 4, q.y, 5, 0, Math.PI * 2); g.fill();
    g.fillStyle = '#1d2733';
    g.fillText(label(s), q.x + 12, q.y + 4);
  }
}

function renderStep() {
  if (!trace || !trace.trace.length) {
    $('where').textContent = trace ? 'No instructions were recorded.' : '';
    $('code').replaceChildren();
    $('regs').replaceChildren();
    drawShapes(0);
    return;
  }
  step = Math.max(0, Math.min(step, trace.trace.length - 1));
  $('slider').value = String(step);
  const t = trace.trace[step], prev = trace.trace[step - 1];
  const fn = trace.protos[t.fn];
  $('where').textContent = `step ${step + 1} of ${trace.trace.length}  ·  ${fn.name}  ·  line ${t.line}  ·  call depth ${t.depth}`;
  const list = $('code');
  list.replaceChildren();
  let cur = null;
  for (const [pc, line, text] of fn.code) {
    const li = el('li');
    li.append(el('span', 'pc', String(pc)), text);
    if (pc === t.pc) { li.className = 'cur'; li.setAttribute('aria-current', 'step'); cur = li; }
    list.append(li);
  }
  if (cur) list.scrollTop = Math.max(0, cur.offsetTop - list.offsetTop - 120);
  const body = $('regs');
  body.replaceChildren();
  t.regs.forEach((v, i) => {
    const tr = el('tr');
    const name = i === fn.thisReg ? `r${i} this` : i < fn.params ? `r${i} arg` : `r${i}`;
    tr.append(el('td', '', name), el('td', '', v));
    if (prev && prev.fn === t.fn && prev.depth === t.depth && prev.regs[i] !== v) tr.className = 'changed';
    body.append(tr);
  });
  const ta = $('source');
  const lines = ta.value.split('\n');
  let start = 0;
  for (let i = 0; i < t.line - 1 && i < lines.length; i++) start += lines[i].length + 1;
  if (document.activeElement !== ta) ta.setSelectionRange(start, start + (lines[t.line - 1] || '').length);
  drawShapes(t.shapes);
}

function run() {
  const src = $('source').value;
  out = [];
  const t0 = performance.now();
  trace = exec(2, src, 4000);
  const ms = performance.now() - t0;
  renderOutput();
  $('status').textContent = `${trace.status ? 'finished with an error' : 'ran'} in ${ms.toFixed(1)} ms, ${trace.steps} instructions recorded${trace.steps >= 4000 ? ' (limit)' : ''}`;
  renderTokens(src, exec(0, src));
  renderAst(exec(1, src));
  $('bytecode').textContent = trace.protos.map(p => `function ${p.name}: ${p.params} params, ${p.regs} registers\n` + p.code.map(([pc, line, text]) => `  ${String(pc).padStart(4)}  [${line}]  ${text}`).join('\n')).join('\n\n');
  $('ic').textContent = trace.ic;
  $('slider').max = String(Math.max(0, trace.trace.length - 1));
  step = 0;
  renderStep();
}

function selectTab(tab) {
  for (const t of document.querySelectorAll('[role=tab]')) {
    const on = t === tab;
    t.setAttribute('aria-selected', String(on));
    $(t.getAttribute('aria-controls')).hidden = !on;
  }
  if (tab.id === 'tab-step') renderStep();
}

async function main() {
  const sel = $('example');
  for (const name of Object.keys(EXAMPLES)) sel.append(new Option(name, name));
  $('source').value = EXAMPLES['Hidden classes'];
  sel.addEventListener('change', () => { $('source').value = EXAMPLES[sel.value]; run(); });
  $('run').addEventListener('click', run);
  $('prev').addEventListener('click', () => { step--; renderStep(); });
  $('next').addEventListener('click', () => { step++; renderStep(); });
  $('slider').addEventListener('input', () => { step = Number($('slider').value); renderStep(); });
  for (const t of document.querySelectorAll('[role=tab]')) t.addEventListener('click', () => selectTab(t));
  window.addEventListener('resize', () => renderStep());
  $('status').textContent = 'loading engine…';
  await load();
  run();
}
main();
