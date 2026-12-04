// JSON.stringify with a replacer function or property list, JSON.parse with a reviver.
console.log(JSON.stringify({ b: 2, a: 1, c: { d: 4, a: 5 }, 1: 'one' }, ['a', 'c', 1, 'a', new String('b')]));
console.log(JSON.stringify({ a: 1, b: 'x', n: { m: 2 }, arr: [1, 'y'] }, function (k, v) { return typeof v === 'number' ? v * 2 : v }));
console.log(JSON.stringify({ a: 1, b: 2 }, (k, v) => k === 'a' ? undefined : v), JSON.stringify(5, (k, v) => k === '' ? [k, v] : v), JSON.stringify({ x: 1 }, function (k, v) { return k === '' ? Object.keys(this) : v }));
console.log(JSON.stringify([1, 2], (k, v) => k === '0' ? undefined : v), JSON.stringify({ a: [1] }, null, '→\t'));
console.log(JSON.parse('{"a":[1,{"b":2}],"c":3}', (k, v) => Array.isArray(v) ? v.length : v));
console.log(JSON.parse('[1,2,3]', (k, v) => k === '1' ? undefined : v), JSON.parse('{"a":1,"b":2}', function (k, v) { return k === 'a' ? undefined : k === '' ? Object.keys(v).join() + typeof this : v }));
const log = []; JSON.parse('{"x":{"y":[true]},"z":null}', (k, v) => { log.push(k + '=' + JSON.stringify(v)); return v }); console.log(log.join(' '));
