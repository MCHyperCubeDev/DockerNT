// The ways to the server over UDP, by WebRTC: udp.py has the other side. One is for the mouse, the keyboard and what is small, and
// another one for sound, so that neither waits for the other, and each can be chosen by itself. Pictures only go over TCP.
// desktop.js uses it where there is one, and does with TCP what it did before there was this.
'use strict';

// mark: what the lines about it begin with.
const over_udp = mark => {
  const kSilence = 1200;     // ms without anything: it has ended, or stopped
  const kPatience = 20000;   // ms until a way that does not come, or does not come back, is given up
  const kAgain = 30000, kSeldom = 300000;  // ms until it is tried again, longer each time
  let servers = null, side = null, again = kAgain, tried = 0, timer = 0, say = null, take = null, hear = null, turned = null, known = false, relayed = false, relay = false;
  let way = 'auto';          // that the user has chosen: that, or direct, relay or tcp

  class Side {
    constructor() {
      this.last = -Infinity;
      this.early = [];
      const peer = this.peer = new RTCPeerConnection({iceServers: servers.map(s => ({urls: `stun:${s}`}))});
      this.channels = Object.fromEntries([...'sab'].map((kind, id) => {
        const channel = peer.createDataChannel(kind, {negotiated: true, id, ordered: false, ...('ab'.includes(kind) ? {maxRetransmits: 0} : {})});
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
    // say(line) sends a line; take(number, data, bytes) gets messages; hear(data) sound; turned(up, relayed) is told when it comes or goes.
    ready(all) { ({say, take, hear, turned} = all); },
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
const udp = over_udp('~'), udp_sound = over_udp('^');
