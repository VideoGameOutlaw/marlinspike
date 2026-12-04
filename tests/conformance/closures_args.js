// closures, default/rest/spread parameters, arguments
function counter() { let n = 0; return { inc: () => ++n, get: () => n }; }
const c1 = counter(), c2 = counter();
c1.inc(); c1.inc(); c2.inc();
console.log(c1.get(), c2.get());
function def(a, b = a * 2, ...rest) { return [a, b, rest]; }
console.log(def(1), def(1, 5, 6, 7), def.length);
function spread(...xs) { return xs.length; }
console.log(spread(...[1, 2, 3], 4, ...'ab'));
function args() { return arguments.length + ":" + arguments[0]; }
console.log(args(9, 8, 7));
const adders = [1, 2, 3].map(k => x => x + k);
console.log(adders.map(f => f(10)));
function fib(n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
console.log(fib(20));
const compose = (...fs) => x => fs.reduceRight((acc, f) => f(acc), x);
console.log(compose(x => x + 1, x => x * 2)(5));
const named = function fact(n) { return n <= 1 ? 1 : n * fact(n - 1); };
console.log(named(10), named.name);
let shadow = 1; function outer() { let shadow = 2; return () => shadow; } console.log(outer()(), shadow);
