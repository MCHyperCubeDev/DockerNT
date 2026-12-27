// Plays what desktop.js hands over, on the browser's audio thread: 8 bytes to skip, then frames of two 16-bit samples.
'use strict';

const kAhead = 3840;   // frames to collect before the first is heard, 80 ms: they come unevenly
const kMost = 14400;   // when more than these wait, the sound has fallen behind the picture
const kRing = 65536;   // a power of two

class Player extends AudioWorkletProcessor {
  constructor() {
    super();
    this.ring = [new Float32Array(kRing), new Float32Array(kRing)];
    this.written = this.read = this.wait = 0;
    this.port.onmessage = ({data}) => this.take(new Int16Array(data, 8));
  }

  take(samples) {
    if (this.read === this.written) this.wait = kAhead;
    for (let i = 0; i + 1 < samples.length; i += 2, ++this.written)
      for (let c = 0; c < 2; ++c) this.ring[c][this.written % kRing] = samples[i + c] / 32768;
    if (this.written - this.read > kMost) this.read = this.written - kAhead;
  }

  process(inputs, [out]) {
    const length = out[0].length;
    if (this.wait > 0) {
      this.wait -= length;
      return true;
    }
    const n = Math.min(length, this.written - this.read);  // the rest stays silent
    for (let i = 0; i < n; ++i, ++this.read)
      for (let c = 0; c < 2; ++c) out[c][i] = this.ring[c][this.read % kRing];
    return true;
  }
}
registerProcessor('player', Player);
