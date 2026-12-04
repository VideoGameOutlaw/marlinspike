// Number -> String (shortest round trip) and String -> Number
const xs = [0.1, 0.2, 0.1 + 0.2, 1 / 3, 2 / 3, 100, 1e21, 1e-7, 123456789012345680000, 5e-324, 1.7976931348623157e308,
  0.000001, 1e-6, 1.5e-7, 123.456, -0, 2 ** 53, 2 ** 53 + 1, 9007199254740993, 4.35, 0.5e-6, 1e100, 3.14159e-10,
  1234.5678e10, 255 / 7, 1 / 7, Math.PI, Math.E, 1e20, 1e22, 0.1 * 3, 4.94065645841247e-324, 2.2250738585072014e-308];
for (const x of xs) console.log(x, String(x), x.toString(), JSON.stringify(x));
console.log((255).toString(16), (255).toString(2), (-7.5).toString(2), (0.5).toString(16), (1e21).toString(36));
console.log((1.005).toFixed(2), (1.45).toFixed(1), (0).toFixed(2), (123.456).toFixed(0), (-1.5).toFixed(0), (1e-10).toFixed(3), (2.5).toFixed(0));
console.log(parseInt("42px"), parseInt("0x1F"), parseInt("101", 2), parseInt("  -17.9"), parseInt("z", 36), parseInt(""));
console.log(parseFloat("3.14abc"), parseFloat(".5"), parseFloat("-1e3x"), parseFloat("Infinityx"), parseFloat("e5"));
console.log(Number("0.1e1"), Number("1_000"), Number("0b101"), Number("0o17"), Number("   "), Number("1.2.3"), Number(".") );
console.log(Number("123456789012345678901234567890"), Number("0.30000000000000004"), Number("2.4703282292062328e-324"));
console.log(Number.MAX_SAFE_INTEGER, Number.EPSILON, Number.MIN_VALUE, Number.MAX_VALUE, Number.isInteger(5.0), Number.isSafeInteger(2 ** 53));
console.log(Math.round(2.5), Math.round(-2.5), Math.round(-0.4), Math.max(), Math.min(1, -0, 0), Math.trunc(-4.7), Math.sign(-3), Math.abs(-7.25));
console.log(0.1 + 0.7, 1.1 * 1.1, 3 * 1.1, 100 / 3, 1e300 * 1e10, -1e300 * 1e10, 2 ** -1074, 2 ** 1023 * 2);
