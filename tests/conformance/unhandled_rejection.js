// An unhandled rejection is reported after the microtask queue drains (later
// jobs still run), the exit status is 1, and the rejected promise survives
// garbage collection even when nothing else refers to it.
function lose() { Promise.reject(new Error("nobody handles " + "this")); }
lose();
const handledLater = Promise.reject(new Error("handled in time"));
Promise.resolve().then(() => handledLater.catch(e => console.log("caught:", e.message)));
const junk = [];
for (let i = 0; i < 3000; i++) junk.push({ i, s: "item " + i, a: [i, i + 1] });
console.log(junk.length);
Promise.resolve().then(() => console.log("jobs after the rejection still run"));
