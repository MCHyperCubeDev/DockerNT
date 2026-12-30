// How evenly pictures are shown that a line brings in bunches: pace.js by itself, with lines that are made here.
//   node tests/x64/webgpu/pace.mjs
import fs from 'node:fs';

const Pace = new Function(`${fs.readFileSync(new URL('../../../web/desktop/pace.js', import.meta.url), 'utf8')}; return Pace;`)();
let failed = 0, seed = 7;
const random = () => (seed = seed * 16807 % 2147483647) / 2147483647;
// Pictures of a program 60 times a second (or `every` ms) for 20 seconds, over a line that takes `way` and stands still again and again.
function show({way = 200, stall = () => 0, every = 1000 / 60, off = false, touch = () => false, clock = 0, long = 40}) {
  const come = [];
  seed = 7;
  let last = 0, still = 0, next = 400;
  for (let t = 0; t < 20000; t += every) {
    while (t + way > next) still = next + stall(), next += 400;
    come.push([Math.round(t), last = Math.max(last, t + way, still)]);
  }
  const pace = new Pace(), waiting = [], shown = [];
  let i = 0;
  for (let now = 3.3; now < 20000 + way + 500; now += 1000 / 60 * (1 + clock)) {
    if (touch(now)) pace.touch(now);
    for (; i < come.length && come[i][1] <= now; ++i) waiting.push([come[i][0], off ? -Infinity : pace.came(come[i][0], come[i][1])]);
    if (touch(now)) for (const w of waiting) w[1] = -Infinity;
    const n = Pace.ready(waiting.map(w => w[1]), now, true);
    if (n) shown.push([now, waiting.splice(0, n).at(-1)[0]]);
  }
  const some = shown.filter(([now]) => now > 8000 && now < 20000), gaps = some.slice(1).map(([now], k) => now - some[k][0]).sort((a, b) => b - a);
  const age = some.map(([now, when]) => now - when - way).sort((a, b) => a - b);
  return {rate: some.length / 12, long: gaps.filter(g => g > long).length, longest: Math.round(gaps[0]), age: Math.round(age[age.length >> 1])};
}
const check = (what, line, good) => {
  const before = show({...line, off: true}), now = show(line), fine = good(now, before);
  console.log(`${fine ? 'PASS' : 'FAIL'}  ${what}: ${now.rate.toFixed(1)} a second, ${now.long} gaps over ${line.long ?? 40} ms, the longest ${now.longest}, later by ${now.age} ms; without: ${before.rate.toFixed(1)}, ${before.long}, ${before.longest}`);
  if (!fine) failed = 1;
};
check('an even line', {}, n => n.rate > 59 && !n.long && n.age < 20);
check('a display that is a little slower', {clock: .001}, n => n.rate > 59 && !n.long && n.age < 25);
check('a line that stands still for 60 to 200 ms', {stall: () => 60 + 140 * random()}, (n, b) => n.rate > 58 && n.long < b.long / 5);
check('a line that stands still for 30 ms', {stall: () => 30}, n => n.rate > 58.5 && !n.long && n.age < 60);
check('a film with 30 pictures a second', {every: 1000 / 30, long: 55, stall: () => 60 + 60 * random()}, (n, b) => n.long < b.long / 10 && n.rate > 29);
check('someone who scrolls', {stall: () => 150 * random(), touch: now => now % 1000 < 17}, (n, b) => n.age <= b.age + 1 && n.rate >= b.rate - 1);
process.exit(failed);
