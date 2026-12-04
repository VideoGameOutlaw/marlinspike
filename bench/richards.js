// A small operating-system scheduler in the style of Richards: tasks with
// priorities pass packets through queues; exercises method calls and objects.
class Packet { constructor(link, id, kind) { this.link = link; this.id = id; this.kind = kind; this.a1 = 0; this.a2 = new Array(4).fill(0); }
  addTo(queue) { this.link = null; if (!queue) return this; let p = queue; while (p.link) p = p.link; p.link = this; return queue; } }
class Task {
  constructor(sched, id, pri, queue) { this.sched = sched; this.id = id; this.pri = pri; this.queue = queue; this.held = false; this.waiting = queue === null; this.count = 0; }
  runnable() { return !this.held && (this.queue !== null || !this.waiting); }
  take() { const p = this.queue; this.queue = p.link; this.waiting = false; return p; }
}
class Idle extends Task { constructor(s, id) { super(s, id, 0, null); this.waiting = false; this.v1 = 1; this.left = 10000; }
  run() { if (--this.left === 0) return this.sched.holdSelf(); if ((this.v1 & 1) === 0) { this.v1 >>= 1; return this.sched.release(4); } this.v1 = (this.v1 >> 1) ^ 0xD008; return this.sched.release(5); } }
class Worker extends Task { constructor(s, id, q) { super(s, id, 1000, q); this.dest = 2; this.n = 0; }
  run(p) { if (!p) return this.sched.waitSelf(); this.dest = this.dest === 2 ? 3 : 2; p.id = this.dest; p.a1 = 0;
    for (let i = 0; i < 4; i++) { if (++this.n > 26) this.n = 1; p.a2[i] = 64 + this.n; } return this.sched.queue(p); } }
class Handler extends Task { constructor(s, id, q) { super(s, id, id === 2 ? 2000 : 3000, q); this.work = null; this.dev = null; }
  run(p) { if (p) { if (p.kind === 1) this.work = p.addTo(this.work); else this.dev = p.addTo(this.dev); }
    if (this.work) { const w = this.work; const c = w.a1; if (c < 4) { if (this.dev) { const d = this.dev; this.dev = d.link; d.a1 = w.a2[c]; w.a1 = c + 1; return this.sched.queue(d); } }
      else { this.work = w.link; return this.sched.queue(w); } }
    return this.sched.waitSelf(); } }
class Device extends Task { constructor(s, id) { super(s, id, id === 4 ? 4000 : 5000, null); this.pending = null; }
  run(p) { if (!p) { if (!this.pending) return this.sched.waitSelf(); const v = this.pending; this.pending = null; return this.sched.queue(v); }
    this.pending = p; this.sched.holdCount++; return this.sched.holdSelf(); } }
class Scheduler {
  constructor() { this.tasks = []; this.cur = null; this.queueCount = 0; this.holdCount = 0; }
  add(t) { this.tasks[t.id] = t; }
  find(id) { return this.tasks[id]; }
  holdSelf() { this.cur.held = true; return this.next(); }
  waitSelf() { this.cur.waiting = true; return this.cur; }
  release(id) { const t = this.find(id); t.held = false; return t.pri > this.cur.pri ? t : this.cur; }
  queue(p) { const t = this.find(p.id); this.queueCount++; p.link = null; p.id = this.cur.id; t.queue = p.addTo(t.queue); return t.pri > this.cur.pri ? t : this.cur; }
  next() { let best = null; for (const t of this.tasks) if (t && t.runnable() && (!best || t.pri > best.pri)) best = t; return best; }
  schedule() { this.cur = this.next(); while (this.cur) { const t = this.cur; const p = t.waiting && t.queue ? t.take() : null; t.count++; this.cur = t.run(p); if (!this.cur || !this.cur.runnable()) this.cur = this.next(); } }
}
let total = 0;
for (let round = 0; round < 10; round++) {
  const s = new Scheduler();
  s.add(new Idle(s, 0));
  let q = new Packet(null, 0, 1); q = new Packet(q, 0, 1); s.add(new Worker(s, 1, q));
  q = new Packet(null, 4, 0); q = new Packet(q, 4, 0); q = new Packet(q, 4, 0); s.add(new Handler(s, 2, q));
  q = new Packet(null, 5, 0); q = new Packet(q, 5, 0); q = new Packet(q, 5, 0); s.add(new Handler(s, 3, q));
  s.add(new Device(s, 4)); s.add(new Device(s, 5));
  s.schedule();
  total += s.queueCount + s.holdCount;
}
console.log(total);
