// Plays what voice.js has fetched, on the browser's audio thread: packets of 20 ms, each with its number, which is its time.
//
// Packets come unevenly. How late each was, compared with the quickest one lately, says how much sound has to be kept so that
// nearly all are there in time: little where the network is steady. To have more or less of it, what is played goes a little
// slower or faster. Where a packet is missing the sound fades, and goes on with it when it comes.
'use strict';

const kSlot = 960, kSlots = 128;   // frames in a packet, and packets that there is room for
const kSpare = 1440;               // frames to have beyond what the late packets need, 30 ms
const kMost = 48000;               // the longest that is waited for late ones
const kLately = 400;               // packets that are looked at for that, 8 s
const kSpan = 15 * 48000;          // frames for which the quickest one counts, once or twice
const kFade = 192;                 // frames that fading takes
const kFar = 19200;                // when it is that far behind, some of it is left out

class Player extends AudioWorkletProcessor {
  constructor() {
    super();
    this.ring = [new Float32Array(kSlot * kSlots), new Float32Array(kSlot * kSlots)];
    this.there = new Float64Array(kSlots).fill(-1);  // the number of the packet in each place
    this.newest = -1;
    this.at = -1;              // what is played next, in frames since the first packet ever; not a whole number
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
    if (number + kSlots < this.newest) this.newest = this.at = -1, this.late = [];  // Windows has started again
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
    this.keep = Math.min(kMost, Math.max(needs, this.keep - 10));  // up at once, down by 10 ms a second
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

  process(inputs, [out]) {
    if (currentFrame - this.told > 12000 && this.voice) this.told = currentFrame, this.voice.postMessage((this.keep - kSpare) / 48);
    if (this.newest < 0) return true;
    const due = currentFrame - this.least() - this.keep;  // what would be played now if all was well
    if (this.at < 0) this.at = this.next(0);
    const behind = due - this.at;
    const speed = behind > 4800 ? 1.02 : behind > 480 ? 1.005 : behind < -480 ? 0.995 : 1;
    for (let i = 0; i < out[0].length; ++i) {
      // A gap ahead, or too much that waits: the sound has gone when it is there.
      const ends = !this.has(this.at + kFade) || !this.has(this.at + 1) || (behind > kFar && this.has(due));
      this.gain = Math.min(1, Math.max(0, this.gain + (ends ? -1 : 1) / kFade));
      if (this.gain === 0) {
        if (behind > kFar && this.has(due)) {
          this.at = due + i;
          this.gain = 1 / kFade;
        } else if (!this.has(this.at) || !this.has(this.at + 1)) {
          // Nothing here. What comes after it is played when its time has come: until then this one may still arrive.
          const next = this.next(this.at + 1);
          if (next < 0 || next > due + i) break;
          this.at = next;
        } else if (this.at > due + i + kSpare) {
          break;  // it had stopped, and goes on when enough has come
        } else {
          this.gain = 1 / kFade;
        }
        if (!this.has(this.at + 1)) break;
      }
      const whole = Math.floor(this.at), part = this.at - whole, a = whole % (kSlot * kSlots), b = (whole + 1) % (kSlot * kSlots);
      const more = this.has(whole + 1);
      for (let c = 0; c < 2; ++c) out[c][i] = this.gain * (this.ring[c][a] * (1 - part) + (more ? this.ring[c][b] : 0) * part);
      this.at += speed;
    }
    return true;
  }
}
registerProcessor('player', Player);
