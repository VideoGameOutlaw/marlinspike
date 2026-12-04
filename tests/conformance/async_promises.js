// promises, the microtask queue and async/await
console.log("sync start");
Promise.resolve(1).then(v => console.log("then", v));
queueMicrotask(() => console.log("microtask"));
new Promise((res, rej) => { console.log("executor"); rej(new Error("nope")); }).catch(e => console.log("caught", e.message)).finally(() => console.log("finally"));
async function add(a, b) { await null; return a + b; }
async function main() {
  const x = await add(1, 2);
  console.log("awaited", x);
  try { await Promise.reject(new TypeError("async boom")); } catch (e) { console.log("async caught", e.message); }
  const all = await Promise.all([1, add(2, 3), Promise.resolve(4)]);
  console.log("all", all);
  const settled = await Promise.allSettled([Promise.reject(1), 2]);
  console.log(JSON.stringify(settled));
  const winner = await Promise.race([new Promise(r => setTimeoutLike(r)), "fast"]);
  console.log("race", winner);
  return "main done";
}
function setTimeoutLike(r) { Promise.resolve().then(() => r("slow")); }
main().then(v => console.log(v));
const order = [];
Promise.resolve().then(() => order.push(1)).then(() => order.push(3));
Promise.resolve().then(() => order.push(2)).then(() => order.push(4)).then(() => console.log("order", order.join("")));
console.log("sync end");
const arrow = async () => "arrow";
arrow().then(console.log);
