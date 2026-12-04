// try/catch/finally, completion values and error types
function f() { try { return "try"; } finally { console.log("finally runs"); } }
console.log(f());
function g() { try { throw new Error("x"); } catch (e) { return "caught " + e.message; } finally { console.log("g finally"); } }
console.log(g());
function h() { for (let i = 0; i < 5; i++) { try { if (i === 2) break; } finally { console.log("iter", i); } } return "done"; }
console.log(h());
function override() { try { return 1; } finally { return 2; } }
console.log(override());
function nested() { try { try { throw new TypeError("inner"); } finally { console.log("inner finally"); } } catch (e) { return e.name + ": " + e.message; } }
console.log(nested());
const errs = [new RangeError("r"), new ReferenceError("ref"), new SyntaxError("s"), new Error("plain", { cause: 1 })];
console.log(errs.map(e => e.name + "/" + (e instanceof Error)).join(","), errs[3].cause);
try { undefinedFunction(); } catch (e) { console.log(e.name, e.message); }
try { (void 0).prop; } catch (e) { console.log(e.message); }
try { let o = {}; o.method(); } catch (e) { console.log(e.message); }
try { throw { custom: true }; } catch ({ custom }) { console.log("custom", custom); }
try { new (class { constructor() { throw 5; } })(); } catch (e) { console.log(e); }
let log = [];
for (const k of ["a", "b"]) { try { if (k === "a") continue; log.push(k); } finally { log.push("f" + k); } }
console.log(log.join(" "));
try { null(); } catch (e) { console.log(e instanceof TypeError); }
try { [].reduce((a, b) => a); } catch (e) { console.log(e.message); }
