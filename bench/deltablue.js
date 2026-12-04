// A one-way constraint solver in the spirit of DeltaBlue: chains of equality
// constraints with strengths, re-planned as edits arrive.
class Variable { constructor(name, value) { this.name = name; this.value = value; this.constraints = []; this.determinedBy = null; this.walk = 0; this.stay = false; } }
class Constraint {
  constructor(strength) { this.strength = strength; }
}
class EqualityConstraint extends Constraint {
  constructor(a, b, strength) { super(strength); this.a = a; this.b = b; this.dir = 0; a.constraints.push(this); b.constraints.push(this); }
  output() { return this.dir === 1 ? this.b : this.a; }
  input() { return this.dir === 1 ? this.a : this.b; }
  execute() { this.output().value = this.input().value; }
}
class Planner {
  constructor() { this.mark = 0; }
  plan(source) {
    this.mark++;
    const todo = [source], order = [];
    source.walk = this.mark;
    while (todo.length) {
      const v = todo.shift();
      for (const c of v.constraints) {
        const other = c.a === v ? c.b : c.a;
        if (other.walk === this.mark) continue;
        if (c.strength < 1 && other.stay) continue;
        c.dir = c.a === v ? 1 : 2;
        other.walk = this.mark;
        other.determinedBy = c;
        order.push(c);
        todo.push(other);
      }
    }
    return order;
  }
}
function chain(n) {
  const vars = [];
  for (let i = 0; i <= n; i++) { const v = new Variable("v" + i, 0); v.stay = i % 5 === 0; vars.push(v); }
  for (let i = 0; i < n; i++) new EqualityConstraint(vars[i], vars[i + 1], i % 7 === 3 ? 0 : 2);
  const p = new Planner();
  let check = 0;
  for (let k = 0; k < 120; k++) {
    vars[0].value = k;
    const plan = p.plan(vars[0]);
    for (const c of plan) c.execute();
    check += vars[n].value + plan.length;
  }
  return check;
}
let sum = 0;
for (let r = 0; r < 16; r++) sum += chain(800);
console.log(sum);
