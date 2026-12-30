// The ways to the server over UDP, by WebRTC: udp.py has the other side. One is for the mouse, the keyboard and what is small, and
// another one for sound, so that neither waits for the other, and each can be chosen by itself; and a third one for pictures.
// desktop.js uses it where there is one, and does with TCP what it did before there was this.
'use strict';

// Puts together what comes in pieces, and answers which have come: web/udp/pictures.go.
class Pieces {
  constructor(channel, take) {
    Object.assign(this, {channel, take, parts: new Map(), done: new Set(), last: -1, seen: new Uint8Array(1024), at: 0, count: 0, timer: 0});
    channel.onmessage = ({data}) => this.piece(data);
  }
  piece(data) {
    const head = new DataView(data), number = head.getUint32(0, true), now = performance.now();
    const ahead = this.last < 0 ? 1 : (number - this.last) | 0;
    if (ahead > 0) {
      for (let n = Math.min(ahead, 1024); --n > 0;) this.seen[(number - n) & 1023] = 0;
      this.last = number, this.at = now;
    }
    if (ahead > -1000) this.seen[number & 1023] = 1;
    if (++this.count >= 32) this.answer();
    else if (!this.timer) this.timer = setTimeout(() => this.answer(), 8);

    const stream = head.getUint16(12, true), of = head.getUint32(4, true), size = head.getUint32(8, true);
    const groups = head.getUint16(14, true), index = head.getUint16(16, true), name = stream * 2 ** 32 + of, kPiece = 1140;
    if (this.done.has(name) || size > 1 << 26) return;
    let one = this.parts.get(name);
    if (!one) {
      const pieces = Math.ceil(size / kPiece), every = Math.max(1, groups);
      const missing = Array.from({length: every}, (_, g) => Math.ceil((pieces - g) / every));
      this.parts.set(name, one = {all: new Uint8Array(size), pieces, there: new Uint8Array(pieces), missing, spare: [], left: pieces});
    }
    const part = new Uint8Array(data, 20);
    if (index >= one.pieces) one.spare[index - one.pieces] = part;
    else if (!one.there[index]) {
      one.all.set(part, index * kPiece);
      one.there[index] = 1, --one.left, --one.missing[index % Math.max(1, groups)];
    }
    // One of the group is missing: it is what is left of the piece for that when the others are taken out.
    const group = index >= one.pieces ? index - one.pieces : groups ? index % groups : -1, spare = one.spare[group];
    if (spare && one.missing[group] === 1) {
      const whole = spare.slice();
      let lost = -1;
      for (let i = group; i < one.pieces; i += groups) {
        if (!one.there[i]) lost = i;
        else for (let at = i * kPiece, end = Math.min(size, at + kPiece), to = 0; at < end; ++at, ++to) whole[to] ^= one.all[at];
      }
      one.all.set(whole.subarray(0, Math.min(kPiece, size - lost * kPiece)), lost * kPiece);
      one.there[lost] = 1, --one.left, --one.missing[group];
    }
    if (one.left) return;
    this.parts.delete(name);
    this.done.add(name);
    if (this.done.size > 2000) this.done.delete(this.done.values().next().value);
    this.take(stream, of, one.all.buffer);
  }
  answer() {
    clearTimeout(this.timer);
    this.timer = this.count = 0;
    if (this.channel.readyState !== 'open') return;
    const body = new Uint8Array(70), head = new DataView(body.buffer);
    head.setUint32(0, this.last, true);
    head.setUint16(4, Math.min(65535, Math.round((performance.now() - this.at) * 10)), true);
    for (let i = 0; i < 512; ++i) if (this.seen[(this.last - 1 - i) & 1023]) body[6 + (i >> 3)] |= 1 << (i & 7);
    this.channel.send(body);
  }
}

// mark: what the lines about it begin with. large: whether pictures go there.
const over_udp = (mark, large = false) => {
  const kSilence = 1200;     // ms without anything: it has ended, or stopped
  const kPatience = 20000;   // ms until a way that does not come, or does not come back, is given up
  const kAgain = 30000, kSeldom = 300000;  // ms until it is tried again, longer each time
  let servers = null, side = null, again = kAgain, tried = 0, timer = 0, say = null, take = null, hear = null, picture = null, turned = null, known = false, relayed = false, relay = false;
  let way = 'auto';          // that the user has chosen: that, or direct, relay or tcp

  class Side {
    constructor() {
      this.last = -Infinity;
      this.early = [];
      const peer = this.peer = new RTCPeerConnection({iceServers: servers.map(s => ({urls: `stun:${s}`}))});
      this.channels = Object.fromEntries([...large ? 'sabp' : 'sab'].map((kind, id) => {
        const channel = peer.createDataChannel(kind, {negotiated: true, id, ordered: false, ...('abp'.includes(kind) ? {maxRetransmits: 0} : {})});
        channel.binaryType = 'arraybuffer';
        return [kind, channel];
      }));
      this.channels.b.onmessage = ({data}) => {
        this.last = performance.now();
        if (this.channels.b.readyState === 'open') this.channels.b.send(data);
        look();
      };
      this.channels.s.onmessage = ({data}) => {
        const head = new DataView(data), body = data.slice(5);
        take(head.getUint32(0, true), head.getUint8(4) ? new TextDecoder().decode(body) : body, data.byteLength);
      };
      this.channels.a.onmessage = ({data}) => hear(data);
      if (large) this.pieces = new Pieces(this.channels.p, picture);
      peer.onicecandidate = ({candidate}) => { if (candidate?.candidate) say(`${mark} c ${JSON.stringify(candidate)}`); };
      peer.setLocalDescription().then(() => say(`${mark} o ${JSON.stringify(peer.localDescription.sdp)}`)).catch(() => {});
    }
    async told(kind, what) {
      if (kind === 'o') {
        await this.peer.setRemoteDescription({type: 'answer', sdp: what});
        for (const one of this.early.splice(0)) this.peer.addIceCandidate(one).catch(() => {});
      } else if (this.peer.remoteDescription) {
        await this.peer.addIceCandidate(what);
      } else {
        this.early.push(what);
      }
    }
    get up() { return performance.now() - this.last < kSilence; }
    close() { this.peer.close(); }
  }

  function begin() {
    clearTimeout(timer);
    timer = 0;
    side?.close();
    relayed = false;  // until the server says so
    tried = performance.now();
    try { side = new Side(); } catch { side = null; }
  }
  function look() {
    const now = performance.now(), up = !!side?.up;
    if (up !== known) turned(known = up, relayed);
    if (up && now - tried > 60000) again = kAgain;
    if (!side || timer || up || now - Math.max(tried, side.last) < kPatience) return;
    side.close();
    side = null;
    timer = setTimeout(begin, again);
    again = Math.min(kSeldom, again * 2);
  }
  setInterval(look, 250);

  return {
    // say(line) sends a line; take(number, data, bytes) gets messages; hear(data) sound; picture(stream, number, data) what is large; turned(up, relayed) is told when it comes or goes.
    ready(all) { ({say, take, hear, picture, turned} = all); },
    told(line) {
      if (line.startsWith('s ')) {
        if (!globalThis.RTCPeerConnection || new URLSearchParams(location.search).get('udp') === '0') return;
        relay = line[2] === '1';
        servers = line.slice(4).split(',').filter(Boolean);
        dispatchEvent(new Event('webnt-line'));
        if (way === 'auto') return begin();
        return this.turn(way);
      }
      if (line.startsWith('r ')) {
        relayed = line[2] === '1';
        return known && turned(known, relayed);
      }
      side?.told(line[0], JSON.parse(line.slice(2))).catch(error => console.warn(error));
    },
    // Whether it is on the way here, too.
    small(message) {
      const channel = side?.channels.s;
      if (known && channel.readyState === 'open' && channel.bufferedAmount < 1 << 16) channel.send(message);
    },
    // Another way, from now on.
    turn(to) {
      way = to;
      if (!servers) return;
      say(`${mark} w ${way}`);
      if (known) turned(known = false, false);
      again = kAgain;
      if (way !== 'tcp') return begin();
      clearTimeout(timer), timer = 0;
      side?.close(), side = null;
    },
    get able() { return !!servers; },   // whether there may be a way at all
    get relay() { return relay; },      // whether the server has one
    get up() { return known; },
    close() { side?.close(), side = null, clearTimeout(timer); },
  };
};
const udp = over_udp('~'), udp_sound = over_udp('^'), udp_pictures = over_udp('%', true);
