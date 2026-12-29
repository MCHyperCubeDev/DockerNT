// Fetches the sound, over connections of its own, so that it neither waits for pictures nor for what the page is doing. A worker:
// desktop.js starts it, and gives it a port to the player (sound.js).
//
// A connection stops for a while whenever something is lost on the way: what comes after that waits until it was sent again. So
// there are two. The second one is quiet as long as the sound comes evenly; when it does not, the same comes over both, and what
// is there first is played. The two seldom stop at the same time.
'use strict';

const kSlot = 960;           // frames in a packet, 20 ms
const kUneven = 100;         // ms that the player has to wait for late packets: from there on both connections are used
const kLasts = 30000;        // ms for which that stays so
const kRates = [[150, 96], [400, 64], [Infinity, 32]];  // up to so many ms of that, so many kilobits a second
let address, player, packed, wanted = false, last = -1, uneven = -Infinity, rate = kRates[0][1];
const lines = [null, null];
let doubled = false;

const decoder = () => {
  const made = new AudioDecoder({
    output(sound) {
      const both = [0, 1].map(planeIndex => {
        const part = new Float32Array(sound.numberOfFrames);
        sound.copyTo(part, {planeIndex, format: 'f32-planar'});
        return part;
      });
      player.postMessage([Math.round(sound.timestamp / 20000), ...both], both.map(p => p.buffer));
      sound.close();
    },
    error() { if (made === decodes) decodes = null; },
  });
  made.configure({codec: 'opus', sampleRate: 48000, numberOfChannels: 2});
  return made;
};
let decodes = null;

// The number of the packet, which is its time in 20 ms, then the packet: Opus, or 16-bit numbers for left and right.
function take({data}) {
  const number = new DataView(data).getUint32(0, true);
  playing(number, data);
}
function playing(number, data) {
  if (number <= last && last - number < 1000) return;  // the other connection was faster
  last = number;
  if (data.byteLength < 4 + kSlot * 4) {  // Opus, which not every server has the program for
    decodes ??= decoder();
    decodes.decode(new EncodedAudioChunk({type: 'key', timestamp: number * 20000, duration: 20000, data: new Uint8Array(data, 4)}));
    return;
  }
  const from = new Int16Array(data, 4), both = [0, 1].map(c => Float32Array.from({length: kSlot}, (_, i) => from[2 * i + c] / 32768));
  player.postMessage([number, ...both], both.map(p => p.buffer));
}

// Over UDP (udp.js) each packet has those before it with it, as nothing is sent again there: u32 number, u16 bytes, Opus.
let quick = false;  // it comes that way, and not over the two connections
function take_quick(data) {
  const head = new DataView(data);
  for (let at = 0; at + 6 <= data.byteLength;) {
    const number = head.getUint32(at, true), size = head.getUint16(at + 4, true);
    if (number > last || last - number >= 1000) playing(number, data.slice(at + 2, at + 6 + size));
    at += 6 + size;
  }
  if (!quick) turn_quick(true);
}
function turn_quick(on) {
  quick = on;
  doubled = false;
  say(lines[0], on ? 'off' : 'on');
  say(lines[1], 'off');
}

const say = (line, text) => { if (line?.readyState === WebSocket.OPEN) line.send(text); };
const both = () => performance.now() - uneven < kLasts;

let bytes = 0;  // that came, for the page to count
setInterval(() => { if (bytes) postMessage({bytes}), bytes = 0; }, 500);

function open(which) {
  const line = lines[which] = new WebSocket(address);
  line.binaryType = 'arraybuffer';
  line.onmessage = e => {
    bytes += e.data.byteLength ?? e.data.length;
    take(e);
  };
  line.onopen = () => {
    say(line, packed ? 'opus' : 'plain');
    say(line, `rate ${rate}`);
    if (!quick && (!which || both())) say(line, 'on');
  };
  line.onclose = () => {
    if (lines[which] !== line) return;
    lines[which] = null;
    setTimeout(() => { if (wanted && !lines[which]) open(which); }, 1000);
  };
}

// Every now and then the player says for how many ms it has to keep sound, because of what comes late.
function judged(late) {
  if (late > kUneven) uneven = performance.now();
  if (!quick && doubled !== both()) say(lines[1], (doubled = both()) ? 'on' : 'off');
  const now = kRates.find(([most]) => late <= most)[1];
  if (now !== rate) for (const line of lines) say(line, `rate ${rate = now}`);
  postMessage({late: Math.round(late), rate: packed ? rate : 1536, lines: doubled ? 2 : 1, udp: quick});
}

onmessage = async ({data}) => {
  if (data.sound) return wanted && packed ? take_quick(data.sound) : undefined;
  if (data.udp === false && quick) turn_quick(false);
  if (data.player) {
    ({player} = data);
    player.onmessage = e => judged(e.data);
    packed = await globalThis.AudioDecoder?.isConfigSupported({codec: 'opus', sampleRate: 48000, numberOfChannels: 2}).then(r => r.supported, () => false) ?? false;
  }
  if ('wanted' in data) ({wanted, address} = data);
  if (packed === undefined) return;
  lines.forEach((line, i) => {
    if (wanted && !line) open(i);
    if (!wanted && line) lines[i] = null, line.close();
  });
};
