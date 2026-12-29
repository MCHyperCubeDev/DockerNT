// The player of the page's sound (sound.js), given packets that come unevenly: a tone keeps its pitch, and has no clicks, while the
// player goes from having little sound in store to having more, and back.
//   node tests/x64/desktop/pitch.mjs [another sound.js]
import {strict as assert} from 'node:assert';
import fs from 'node:fs';
import vm from 'node:vm';

const code = fs.readFileSync(process.argv[2] ?? new URL('../../../web/desktop/sound.js', import.meta.url), 'utf8');
const kRate = 48000, kSlot = 960, kSeconds = 60;

// What is heard, and how much the player kept, of a sound that comes `late(ms)` ms late.
function play(sound, late) {
  let Player;
  const world = vm.createContext({currentFrame: 0, AudioWorkletProcessor: class { port = {}; }, registerProcessor: (_, made) => { Player = made; }});
  vm.runInContext(code, world);
  const player = new Player(), voice = {postMessage() {}}, heard = new Float32Array(kSeconds * kRate), kept = [];
  player.port.onmessage({data: {port: voice}});
  const packets = Array.from({length: kSeconds * 50}, (_, n) => ({n, at: (n + 1) * kSlot + late(n * 20) * 48})).sort((a, b) => a.at - b.at || a.n - b.n);
  for (let frame = 0; frame < heard.length; frame += 128) {
    world.currentFrame = frame;
    while (packets[0]?.at <= frame) {
      const {n} = packets.shift(), part = Float32Array.from({length: kSlot}, (_, i) => sound((n * kSlot + i) / kRate));
      voice.onmessage({data: [n, part, part.slice()]});
    }
    const out = [new Float32Array(128), new Float32Array(128)];
    player.process([], [out]);
    heard.set(out[0].subarray(0, heard.length - frame), frame);
    kept.push(player.keep / 48);
  }
  return {heard, kept: [Math.min(...kept.slice(400)), Math.max(...kept)]};
}

// Steady, then uneven for 10 s, then steady again. The same in every run.
let seed = 1;
const random = () => (seed = seed * 16807 % 2147483647) / 2147483647;
const uneven = ms => ms > 10000 && ms < 20000 ? random() * 150 : random() * 5;

const kTone = 440, wave = t => 0.5 * Math.sin(2 * Math.PI * kTone * t);
const {heard, kept} = play(wave, uneven);
assert.ok(kept[1] - kept[0] > 80, `it kept from ${kept[0]} to ${kept[1]} ms`);

// The pitch in every quarter of a second in which there was sound all the time: from where the wave goes up through zero.
let worst = 0, looked = 0, most = 0;
for (let from = kRate; from + 12000 <= heard.length; from += 12000) {
  const part = heard.subarray(from, from + 12000), ups = [];
  let quiet = 0;
  for (let i = 1; i < part.length; ++i) {
    if (part[i - 1] < 0 && part[i] >= 0) ups.push(i - part[i] / (part[i] - part[i - 1]));
    quiet = Math.max(quiet, i - (ups.at(-1) ?? 0));
  }
  if (quiet > 300) continue;  // a gap: what is missing cannot be played
  ++looked;
  for (let i = 1; i < part.length; ++i) most = Math.max(most, Math.abs(part[i] - part[i - 1]));
  worst = Math.max(worst, Math.abs(1200 * Math.log2(kRate * (ups.length - 1) / (ups.at(-1) - ups[0]) / kTone)));
}
console.log(`${looked} quarters of a second, ${kept.map(Math.round).join(' to ')} ms kept: at most ${worst.toFixed(1)} cents off; steps of ${most.toFixed(4)}, of the tone ${(Math.PI * kTone / kRate).toFixed(4)}`);
assert.ok(looked > 200, `${looked} with sound`);
assert.ok(worst < 3, 'the pitch has changed');
assert.ok(most < Math.PI * kTone / kRate * 1.1, 'it clicks');

// It gets rid of what it has too much of with music too, whose notes are not alike.
const notes = [220, 277.2, 329.6, 440, 554.4], music = t => 0.15 * notes.reduce((all, f, i) => all + Math.sin(2 * Math.PI * f * (1 + (Math.floor(t * 4) + i) % 3 / 8) * t), 0);
const tune = play(music, uneven);
assert.ok(tune.heard.subarray(-kRate).some(v => Math.abs(v) > 0.1));
console.log('PASS: the sound keeps its pitch');
