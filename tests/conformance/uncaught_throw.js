// An uncaught exception ends the program at once: promise jobs that were
// already queued never run, and the exit status is 1 (as in Node).
console.log("before");
(async () => { await null; console.log("async continuation must not run"); })();
Promise.resolve().then(() => console.log("then callback must not run"));
queueMicrotask(() => console.log("queued microtask must not run"));
const o = null;
o.x;
console.log("after the throw must not run");
