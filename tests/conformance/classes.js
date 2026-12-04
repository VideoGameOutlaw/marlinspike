// classes, inheritance, super, getters/setters, static members
class Animal {
  constructor(name) { this.name = name; }
  speak() { return `${this.name} makes a sound`; }
  get upper() { return this.name.toUpperCase(); }
  set upper(v) { this.name = v.toLowerCase(); }
  static create(n) { return new this(n); }
  toString() { return "Animal(" + this.name + ")"; }
}
class Dog extends Animal {
  constructor(name, breed) { super(name); this.breed = breed; }
  speak() { return super.speak() + " (woof)"; }
  static create(n) { return super.create(n + "!"); }
}
const d = new Dog("rex", "lab");
console.log(d.speak(), d.upper, d instanceof Dog, d instanceof Animal);
d.upper = "MAX";
console.log(d.name, String(d), `${d}`);
console.log(Dog.create("fido").name, Object.getPrototypeOf(Dog) === Animal);
console.log(typeof Dog, Dog.name, d.constructor.name, Object.keys(d));
try { Dog("x"); } catch (e) { console.log(e.constructor.name, e.message); }
class Base { constructor() { this.kind = "base"; } }
class Derived extends Base { constructor() { try { this.x = 1; } catch (e) { console.log(e.constructor.name); } super(); } }
console.log(new Derived().kind);
class MyErr extends Error { constructor(m) { super(m); this.name = "MyErr"; } }
try { throw new MyErr("bad"); } catch (e) { console.log(e instanceof MyErr, e instanceof Error, e.message, String(e)); }
class Point { constructor(x, y) { this.x = x; this.y = y; } get len() { return Math.sqrt(this.x * this.x + this.y * this.y); } }
console.log(new Point(3, 4).len, new Point(1, 2));
const obj = { get v() { return 42; }, set v(x) { this.w = x; }, method() { return this.v; } };
obj.v = 9;
console.log(obj.v, obj.w, obj.method());
