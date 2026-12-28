// What the wheel will move, shown before the server has done it: for the desktop's picture (ahead.js), and for what programs draw
// with the GPU (gpu.js). How far a turn of the wheel goes only the program knows, so the first one in each place is watched. After
// that the picture moves at once, by as much as the server has not yet done; what comes into view then is empty until it is there.
'use strict';

class Pane {
  static kLate = 700;       // ms longer than a round trip until a turn that has done nothing is given up
  static kSettled = 400;    // ms without a change: that was all of it
  static kLongest = 3000;   // ms longer than a round trip: what still changes then, a video, is not because of the wheel

  gain = 0;                 // pixels for a turn by 1
  area = null;              // left, top, right, bottom of what moves
  turns = [];               // that the server has not done: how many pixels are left, and since when
  shown = 0;                // by how much the picture is moved now: it goes to what is left of the turns, smoothly
  away = 500;               // ms, a round trip
  end = 0;                  // the direction in which it went no further, 1 or -1
  turned = 0; went = 0;     // since it was at rest
  last = -1e9; moved = -1e9; stepped = 0;

  constructor(x, y) { this.x = x, this.y = y; }

  has(x, y) {
    if (!this.area) return Math.abs(x - this.x) < 100 && Math.abs(y - this.y) < 100;
    const [l, t, r, b] = this.area;
    return x >= l && x < r && y >= t && y < b;
  }
  get left() { return this.turns.reduce((all, t) => all + t.left, 0); }
  // How long nothing may come of the wheel: longer before anything is known of the place, as nothing wrong is shown meanwhile.
  get late() { return this.away + (this.gain ? 1 : 2) * Pane.kLate; }
  // Whether pictures have to be looked at for what has moved.
  busy(now) { return this.turns.length > 0 || Math.abs(this.shown) >= 0.5 || now - this.last < this.late ||
                       now - this.moved < Pane.kSettled && now - this.last < this.away + Pane.kLongest; }

  learn(now) {
    if (this.turned && now - this.last > (this.moved > this.last ? this.away + Pane.kSettled : this.late) && now - this.moved > Pane.kSettled) {
      const gain = this.went / this.turned;
      // Less than before: it has come to an end on the way.
      if (gain > Math.max(0.01, this.gain * 0.95)) this.gain = this.gain && gain > this.gain * 2 ? this.gain : gain;
      this.turned = this.went = 0;
    }
  }
  turn(by, now, away) {
    this.learn(now);
    if (!this.busy(now)) this.turned = this.went = 0, this.stepped = now;
    this.last = now;
    this.away = away;
    this.turned += by;
    if (!this.gain || !this.area || Math.sign(by) === this.end) return;
    const most = (this.area[3] - this.area[1]) * 0.8, left = this.left;  // some of what is there stays to be seen
    const go = Math.max(-most, Math.min(most, left + by * this.gain)) - left;
    if (go) this.turns.push({left: go, all: go, at: now});
  }
  // The server's picture has moved by this much, down when it is more than 0.
  went_by(by, area, now) {
    this.moved = now;
    this.went += by;
    this.end = 0;
    // All of the pane may only be seen to move in several steps.
    this.area = this.area ? [Math.min(this.area[0], area[0]), Math.min(this.area[1], area[1]), Math.max(this.area[2], area[2]), Math.max(this.area[3], area[3])] : area;
    let rest = by;
    for (const turn of this.turns) {
      if (Math.sign(turn.left) !== Math.sign(rest)) continue;
      const some = Math.sign(rest) * Math.min(Math.abs(turn.left), Math.abs(rest));
      turn.left -= some;
      rest -= some;
      this.shown -= some;  // what is seen stays where it is
    }
    this.turns = this.turns.filter(t => t.left);
  }
  // There is another picture, not one that has moved: what the server has had the time to do is in it.
  redrawn(now) {
    this.moved = now;
    this.turns = this.turns.filter(t => now - t.at < this.away * 0.8);
  }
  // By how many pixels the picture is to be moved now.
  step(now) {
    const passed = Math.min(100, now - this.stepped);
    this.stepped = now;
    for (const t of this.turns) if (now - Math.max(t.at, t.left === t.all ? 0 : this.moved) > this.away + Pane.kLate) {
      if (t.left === t.all) this.end = Math.sign(t.all);
      t.left = 0;
    }
    this.turns = this.turns.filter(t => t.left);
    this.learn(now);
    const to = this.left;
    this.shown += (to - this.shown) * (1 - Math.exp(-passed / 35));
    if (Math.abs(to - this.shown) < 0.5) this.shown = to;
    return Math.round(this.shown);
  }
}

// The panes of one window. The last one that was turned is the one that moves.
class Panes {
  all = [];
  current = null;
  at(x, y) {
    this.current = this.all.find(p => p.has(x, y));
    if (!this.current) {
      this.all.push(this.current = new Pane(x, y));
      if (this.all.length > 8) this.all.shift();
    }
    return this.current;
  }
}

// Finds out how far a picture has moved up or down, from numbers for its rows: `rows` of them for each of the strips, side by side,
// that it is cut into. What moves is where the pointer is, in the strip `at`. Null if nothing has: `changed` says how much is new.
function found_moved(before, after, rows, at) {
  const strips = after.length / rows, votes = new Map();
  let all = 0, changed = 0, looked = 0;
  const look = s => {
    ++looked;
    const where = new Map();
    for (let y = 0; y < rows; ++y) {
      const n = before[s * rows + y];
      where.set(n, where.has(n) ? -1 : y);
    }
    for (let y = 0; y < rows; ++y) {
      const n = after[s * rows + y];
      if (n === before[s * rows + y]) continue;
      ++changed;
      const from = where.get(n);
      if (from >= 0) votes.set(y - from, (votes.get(y - from) ?? 0) + 1), ++all;
    }
  };
  const first = Math.max(0, at - 3), end = Math.min(strips, at + 4);
  for (let s = first; s < end; ++s) look(s);
  // The pointer may be where the page has nothing.
  if (changed < 24) for (let s = 0; s < strips; ++s) if (s < first || s >= end) look(s);
  const [by, most] = [...votes].reduce((a, b) => b[1] > a[1] ? b : a, [0, 0]);
  if (most < 12 || most < all * 0.5) return {by: 0, changed: changed / (looked * rows)};
  let top = rows, bottom = 0, left = at, right = at + 1;
  const moves = s => {
    let n = 0, t = rows, b = 0;
    for (let y = Math.max(0, by); y < Math.min(rows, rows + by); ++y) {
      const now = after[s * rows + y];
      if (now === before[s * rows + y - by] && now !== before[s * rows + y]) ++n, t = Math.min(t, y, y - by), b = Math.max(b, y + 1, y - by + 1);
    }
    if (n < 4) return false;
    top = Math.min(top, t), bottom = Math.max(bottom, b);
    return true;
  };
  // Strips without anything in them do not seem to move: they are between others that do.
  for (let s = 0; s < strips; ++s) if (moves(s)) left = Math.min(left, s), right = Math.max(right, s + 1);
  return {by, left, right, top, bottom, changed: 1};
}
