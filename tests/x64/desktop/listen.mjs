// Hears what a page plays: put in before the page loads, it listens where the page's sound goes out.
export const ears = context => context.addInitScript(() => {
  const connect = AudioNode.prototype.connect;
  AudioNode.prototype.connect = function (to, ...rest) {
    if (to === this.context.destination) {
      const split = this.context.createChannelSplitter(2);
      connect.call(this, split);
      window.ears = [0, 1].map(channel => {
        const ear = this.context.createAnalyser();
        ear.fftSize = 8192;
        ear.smoothingTimeConstant = 0;
        connect.call(split, ear, channel);
        return ear;
      });
    }
    return connect.call(this, to, ...rest);
  };
});

// For left and right: the loudest pitch in Hz, how loud the loudest sample is, and the longest silence, in samples.
export const hear = page => page.evaluate(() => (window.ears ?? []).map(ear => {
  const levels = new Float32Array(ear.frequencyBinCount), samples = new Float32Array(ear.fftSize);
  ear.getFloatFrequencyData(levels);
  ear.getFloatTimeDomainData(samples);
  let best = 0, loud = 0, silent = 0, silence = 0;
  levels.forEach((v, i) => { if (v > levels[best]) best = i; });
  for (const v of samples) {
    loud = Math.max(loud, Math.abs(v));
    silence = Math.max(silence, silent = v ? 0 : silent + 1);
  }
  return {pitch: best * ear.context.sampleRate / ear.fftSize, loud, silence};
}));
