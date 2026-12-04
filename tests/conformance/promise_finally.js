// Promise.prototype.finally waits for the promise its callback returns, passes
// on a rejection from it, and takes the same number of ticks as in Node.
const log = [];
Promise.resolve(1).finally(() => new Promise(r => { log.push("wait"); Promise.resolve().then(() => { log.push("done"); r(); }); })).then(v => log.push("value " + v));
Promise.resolve(1).finally(() => Promise.reject("from finally")).catch(e => log.push("rejected " + e));
Promise.reject(2).finally(() => 5).catch(e => log.push("kept " + e));
Promise.resolve(3).finally(() => { throw "thrown"; }).catch(e => log.push("threw " + e));
Promise.resolve(4).finally(() => 9).then(v => log.push("passes " + v));
let q = Promise.resolve();
for (let i = 0; i < 8; i++) q = q.then(() => log.push("tick" + i));
q.then(() => console.log(log.join("\n")));
