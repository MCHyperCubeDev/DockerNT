// Plays what voice.js has fetched, on the browser's audio thread: packets of 20 ms, each with its number, which is its time.
//
// Packets come unevenly. How late each was, compared with the quickest one lately, says how much sound has to be kept so that
// nearly all are there in time: little where the network is steady. To have more or less of it, a few milliseconds are left out or
// played twice, where the sound repeats itself, so that nobody hears it: played faster or slower, it would have another pitch.
// Where a packet is missing the sound fades, and goes on with it when it comes.
'use strict';

const kSlot = 960, kSlots = 128;   // frames in a packet, and packets that there is room for
const kSpare = 1440;               // frames to have beyond what the late packets need, 30 ms
const kMost = 48000;               // the longest that is waited for late ones
const kLately = 400;               // packets that are looked at for that, 8 s
const kSpan = 15 * 48000;          // frames for which the quickest one counts, once or twice
const kFade = 192;                 // frames that fading takes
const kBlend = 480;                // frames in which one place of the sound goes over into another
const kLeast = 240, kLargest = 960;  // how far these may be apart: the lowest notes repeat after 20 ms
const kFar = 19200;                // when it is that far behind, some of it is left out

class Player extends AudioWorkletProcessor {
  constructor() {
    super();
    this.ring = [new Float32Array(kSlot * kSlots), new Float32Array(kSlot * kSlots)];
    this.there = new Float64Array(kSlots).fill(-1);  // the number of the packet in each place
    this.newest = -1;
    this.at = -1;              // what is played next, in frames since the first packet ever
    this.old = -1;             // the same of what is blended out
    this.blend = 0;            // how many frames of that are left
    this.rest = 0;             // when to look for the next place to do so
    this.gain = 0;
    this.late = [];            // of the last packets, against the server's clock
    this.quickest = [[0, Infinity], [0, Infinity]];
    this.keep = kSpare;
    this.told = 0;
    this.port.onmessage = ({data}) => {
      if (data.port) data.port.onmessage = e => this.take(e.data), this.voice = data.port;
    };
  }

  take([number, ...both]) {
    if (number + kSlots < this.newest) this.newest = this.at = -1, this.late = [], this.there.fill(-1);  // Windows has started again
    if (this.there[number % kSlots] === number) return;  // another way was faster
    if (both[0].length !== kSlot || number * kSlot + kSlot <= this.at) return this.judge(number);
    both.forEach((part, c) => this.ring[c].set(part, number % kSlots * kSlot));
    this.there[number % kSlots] = number;
    this.newest = Math.max(this.newest, number);
    this.judge(number);
  }

  judge(number) {
    const late = currentFrame - number * kSlot;
    if (currentFrame - this.quickest[0][0] > kSpan) this.quickest = [[currentFrame, late], this.quickest[0]];
    this.quickest[0][1] = Math.min(this.quickest[0][1], late);
    this.late.push(late);
    if (this.late.length > kLately) this.late.shift();
    const sorted = Float64Array.from(this.late).sort(), needs = sorted[Math.floor((sorted.length - 1) * 0.985)] - this.least() + kSpare;
    this.keep = Math.min(kMost, Math.max(needs, this.keep - 5));  // up at once, down by 5 ms a second
  }
  least() { return Math.min(this.quickest[0][1], this.quickest[1][1]); }

  has(frame) {
    const number = Math.floor(frame / kSlot);
    return this.there[number % kSlots] === number;
  }
  // The first frame from there on that has come, -1 when there is none.
  next(frame) {
    for (let n = Math.max(Math.floor(frame / kSlot), this.newest - kSlots + 1); n <= this.newest; ++n) if (this.there[n % kSlots] === n) return Math.max(frame, n * kSlot);
    return -1;
  }

  // Goes on somewhat later in the sound (way 1), or earlier (-1), where it is most like here; unless it is unlike everywhere.
  jump(way, like) {
    const size = kSlot * kSlots, [left, right] = this.ring, at = this.at;
    const first = way > 0 ? at : at - kLargest, end = way > 0 ? at + kLargest + kBlend : at + kBlend;
    for (let f = first; f < end + kSlot; f += kSlot) if (!this.has(Math.min(f, end))) return false;
    const value = f => left[f % size] + right[f % size];
    const alike = (by, step) => {
      let xy = 0, xx = 0, yy = 0;
      for (let i = 0; i < kBlend; i += step) {
        const x = value(at + i), y = value(at + by + i);
        xy += x * y, xx += x * x, yy += y * y;
      }
      const loud = Math.max(xx, yy) * step / kBlend;
      return loud < 1e-6 ? 1 : xy / Math.sqrt(xx * yy + 1e-12);  // silence is like silence
    };
    let best = -1, by = 0;
    for (let d = kLeast; d <= kLargest; d += 4) {
      const now = alike(way * d, 4);
      if (now > best) best = now, by = way * d;
    }
    for (let d = by - 3, middle = by; d <= middle + 3; ++d) {
      const now = Math.abs(d) >= kLeast && Math.abs(d) <= kLargest ? alike(d, 1) : -1;
      if (now > best) best = now, by = d;
    }
    if (best < like) return false;
    this.old = at;
    this.at += by;
    this.blend = kBlend;
    return true;
  }

  process(inputs, [out]) {
    if (currentFrame - this.told > 12000 && this.voice) this.told = currentFrame, this.voice.postMessage((this.keep - kSpare) / 48);
    if (this.newest < 0) return true;
    const due = currentFrame - this.least() - this.keep;  // what would be played now if all was well
    if (this.at < 0) this.at = this.next(0);
    const behind = due - this.at;
    const off = Math.abs(behind);
    if (off > kLeast * 2 && off <= kFar && !this.blend && this.gain === 1 && currentFrame >= this.rest) {
      // The further it is off, the less it is choosy.
      const done = this.jump(Math.sign(behind), off > 9600 ? 0 : off > 4800 ? 0.5 : 0.8);
      this.rest = currentFrame + (!done ? 1024 : off > 4800 ? 9600 : 24000);
    }
    for (let i = 0; i < out[0].length; ++i) {
      // A gap ahead, or too much that waits: the sound has gone when it is there.
      const ends = !this.has(this.at + kFade) || !this.has(this.at) || (behind > kFar && this.has(due));
      this.gain = Math.min(1, Math.max(0, this.gain + (ends ? -1 : 1) / kFade));
      if (this.gain === 0) {
        this.blend = 0;
        if (behind > kFar && this.has(due)) {
          this.at = due + i;
          this.gain = 1 / kFade;
        } else if (!this.has(this.at)) {
          // Nothing here. What comes after it is played when its time has come: until then this one may still arrive.
          const next = this.next(this.at + 1);
          if (next < 0 || next > due + i) break;
          this.at = next;
        } else if (this.at > due + i + kSpare) {
          break;  // it had stopped, and goes on when enough has come
        } else {
          this.gain = 1 / kFade;
        }
        if (!this.has(this.at)) break;
      }
      const size = kSlot * kSlots, old = this.blend / kBlend;
      for (let c = 0; c < 2; ++c) out[c][i] = this.gain * (this.ring[c][this.at % size] * (1 - old) + (old && this.ring[c][this.old % size]) * old);
      if (this.blend) --this.blend, ++this.old;
      ++this.at;
    }
    return true;
  }
}
registerProcessor('player', Player);
