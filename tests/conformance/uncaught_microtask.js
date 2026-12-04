// A queueMicrotask callback that throws is an uncaught exception: the jobs
// queued behind it never run and the exit status is 1.
Promise.resolve().then(() => console.log("first job runs"));
queueMicrotask(() => { console.log("second job throws"); throw new RangeError("from a microtask"); });
Promise.resolve().then(() => console.log("third job must not run"));
console.log("sync end");
