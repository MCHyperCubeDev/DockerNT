// The way to the server over UDP, by WebRTC: udp.py has the other side. Two connections, so that nothing small waits behind pictures.
// desktop.js uses it where there is one, and does with TCP what it did before there was this.
'use strict';

const udp = (() => {
  const kSilence = 1200;     // ms without anything: it has ended, or stopped
  const kPatience = 20000;   // ms until a way that does not come, or does not come back, is given up
  const kAgain = 30000, kSeldom = 300000;  // ms until it is tried again, longer each time
  let servers = null, sides = [], again = kAgain, tried = 0, timer = 0, say = null, take = null, hear = null, turned = null, known = false, relayed = false;

  class Side {
    constructor(number) {
      this.last = -Infinity;
      this.pictures = new Map();  // by number, those of which only a part is here
      this.early = [];
      const peer = this.peer = new RTCPeerConnection({iceServers: servers.map(s => ({urls: `stun:${s}`}))});
      this.channels = Object.fromEntries([...'sapb'].map((kind, id) => {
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
      this.channels.p.onmessage = ({data}) => this.piece(data);
      peer.onicecandidate = ({candidate}) => { if (candidate?.candidate) say(`~ ${number} c ${JSON.stringify(candidate)}`); };
      peer.setLocalDescription().then(() => say(`~ ${number} o ${JSON.stringify(peer.localDescription.sdp)}`)).catch(() => {});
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
    piece(data) {
      const [number, size, at] = new Uint32Array(data, 0, 3), part = new Uint8Array(data, 12);
      if (at + part.length > size || size > 1 << 28) return;
      let one = this.pictures.get(number);
      if (!one) this.pictures.set(number, one = {all: new Uint8Array(size), there: 0});
      if (one.all.length !== size) return;
      one.all.set(part, at);
      one.there += part.length;
      take(null, null, data.byteLength);
      if (one.there < size) return;
      this.pictures.delete(number);
      take(number, one.all.buffer, 0);
    }
    get up() { return performance.now() - this.last < kSilence; }
    close() { this.peer.close(); }
  }

  function begin() {
    clearTimeout(timer);
    timer = 0;
    sides.forEach(s => s.close());
    tried = performance.now();
    try { sides = [new Side(0), new Side(1)]; } catch { sides = []; }
  }
  function look() {
    const now = performance.now(), up = !!sides[0]?.up;
    if (up !== known) turned(known = up, relayed);
    if (up && now - tried > 60000) again = kAgain;
    if (!sides.length || timer || sides.every(s => s.up) || now - Math.max(tried, ...sides.map(s => s.last)) < kPatience) return;
    sides.forEach(s => s.close());
    sides = [];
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
        servers = line.slice(2).split(',').filter(Boolean);
        return begin();
      }
      if (line.startsWith('r ')) {
        relayed = line[2] === '1';
        return known && turned(known, relayed);
      }
      sides[Number(line[0])]?.told(line[2], JSON.parse(line.slice(4))).catch(error => console.warn(error));
    },
    // Whether it is on the way here, too.
    small(message) {
      const channel = sides[0]?.channels.s;
      if (known && channel.readyState === 'open' && channel.bufferedAmount < 1 << 16) channel.send(message);
    },
    // Pictures before this one have come another way.
    past(number) { for (const {pictures} of sides) for (const n of pictures.keys()) if (n < number) pictures.delete(n); },
    get up() { return known; },
    get pictures() { return !!sides[1]?.up; },
    close() { sides.forEach(s => s.close()), sides = [], clearTimeout(timer); },
  };
})();
