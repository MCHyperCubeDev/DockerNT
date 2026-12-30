// When a program's pictures are shown (gpu.js). They are presented evenly, but a line brings them in bunches: many at once after a
// moment without any. While they come one after another, as those of a video or an animation do, each is shown as much later than
// it was presented as the late ones lately needed. Whoever presses, types or scrolls wants the answer at once: then nothing waits.
'use strict';

class Pace {
  static kMost = 250;     // ms that a picture may wait
  static kQuiet = 2000;   // ms after the last press, turn or key
  static kSpan = 4000;    // ms in which it is looked at how late they come
  static kFlowing = 15;   // pictures in a second, or it is not a movement
  static kLeast = 8;      // ms: less is not seen

  late = [];              // [when it came, how much later than presented by the kernel's clock], the oldest first
  wait = 0;               // ms, now
  most = Pace.kMost;      // what there is memory for
  touched = -1e9;
  stepped = 0;
  due = -Infinity;        // of the last one

  touch(now) {
    this.touched = now;
    this.wait = 0;
    this.due = -Infinity;
  }
  // One that was presented at `when` has come. Returns when it is to be shown; -Infinity: at once.
  came(when, now) {
    const last = this.late.at(-1), took = now - when;
    // The clock began anew, or the way there is another one.
    if (last && Math.abs(took - last[1]) > 5000) this.late = [], this.wait = 0;
    this.late.push([now, took]);
    while (this.late[0][0] < now - Pace.kSpan) this.late.shift();
    const passed = Math.min(100, now - this.stepped), flowing = this.late.length > Pace.kFlowing && this.late.at(-1 - Pace.kFlowing)[0] > now - 1000;
    this.stepped = now;
    if (!flowing || now - this.touched < Pace.kQuiet) return this.wait = 0, this.due = -Infinity;
    const sorted = this.late.map(l => l[1]).sort((a, b) => a - b), least = sorted[0];
    let wanted = Math.min(Pace.kMost, this.most, sorted.at(-1) - least);
    if (wanted < Pace.kLeast) wanted = 0;
    // Not by a jump: it gets later by going on at three quarters of its speed, and catches up unseen.
    this.wait = wanted > this.wait ? Math.min(wanted, this.wait + passed / 3) : Math.max(wanted, this.wait - passed / 50);
    if (!this.wait) return this.due = -Infinity;
    return this.due = Math.max(this.due, when + least + this.wait);
  }
  // Which of those that have come, by when each is due, are shown with the display's picture that begins now: how many of them.
  // One for each of its pictures where that is possible, though the two clocks are not the same.
  static ready(dues, now, begins) {
    let n = 0;
    while (n < dues.length && dues[n] <= now - Pace.kLeast) ++n;
    if (begins && !n && dues.length && dues[0] <= now + Pace.kLeast) ++n;
    while (n && n < dues.length && dues[n] === dues[n - 1]) ++n;  // presented at once
    return n;
  }
}
