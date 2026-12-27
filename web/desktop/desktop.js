// The desktop in the browser: gateway.py has what goes over the wire.
'use strict';

const canvas = document.getElementById('screen');
const keys = document.getElementById('keys');
const say = document.getElementById('say');
const paint = canvas.getContext('2d', {alpha: false});
const socket = new WebSocket(location.origin.replace(/^http/, 'ws') + '/session');
socket.binaryType = 'arraybuffer';
const send = line => { if (socket.readyState === WebSocket.OPEN) socket.send(line); };

// ---- the picture ----

async function inflate(bytes) {
  const stream = new Blob([bytes]).stream().pipeThrough(new DecompressionStream('deflate'));
  return new Uint8ClampedArray(await new Response(stream).arrayBuffer());
}

async function draw(data) {
  const [x, y, width, height] = new Uint16Array(data, 0, 4);
  const pixels = await inflate(new Uint8Array(data, 8));
  for (let i = 0; i < pixels.length; i += 4) {
    const blue = pixels[i];
    pixels[i] = pixels[i + 2];
    pixels[i + 2] = blue;
    pixels[i + 3] = 255;
  }
  paint.putImageData(new ImageData(pixels, width, height), x, y);
  document.documentElement.dataset.pictures = Number(document.documentElement.dataset.pictures || 0) + 1;
  send('a');
}

// The numbers of the system's pointers (IDC_*); 0 is none.
const kPointers = {0: 'none', 32513: 'text', 32514: 'wait', 32515: 'crosshair', 32642: 'nwse-resize', 32643: 'nesw-resize', 32644: 'ew-resize',
                   32645: 'ns-resize', 32646: 'move', 32648: 'not-allowed', 32649: 'pointer', 32650: 'progress', 32651: 'help'};
let ended = '';

function told(line) {
  const rest = line.slice(2);
  switch (line[0]) {
  case 'f': {
    const [width, height] = rest.split(' ').map(Number);
    canvas.width = width;
    canvas.height = height;
    say.textContent = '';
    break;
  }
  case 'q':
    canvas.style.cursor = kPointers[rest] ?? 'default';
    break;
  case 'p':
    navigator.clipboard?.writeText(rest.replace(/\\(.)/g, (_, c) => c === 'n' ? '\n' : c)).catch(() => {});  // if the browser lets us
    break;
  case 'x':
    ended = 'Windows has ended.';
    break;
  case 't':
    ended = 'The desktop is open in another window.';
    break;
  }
}

// ---- the sound ----

// Browsers play nothing before the user has pressed something. Until then no sound is asked for.
let player = null;
const audio = new AudioContext({sampleRate: 48000});
audio.audioWorklet.addModule('/sound.js').then(() => {
  player = new AudioWorkletNode(audio, 'player', {numberOfInputs: 0, outputChannelCount: [2]});
  player.connect(audio.destination);
  listen();
}).catch(error => console.error(error));
const listen = () => send(`s ${player && audio.state === 'running' ? 1 : 0}`);
audio.onstatechange = listen;
for (const type of ['pointerdown', 'pointerup', 'keydown']) addEventListener(type, () => {
  if (audio.state !== 'running') audio.resume().catch(() => {});
}, {capture: true});

// One after the other: a picture that is unpacked later must not go over a newer one.
let last = Promise.resolve();
socket.onmessage = ({data}) => {
  if (typeof data !== 'string' && !new Uint16Array(data, 0, 4)[2]) {  // sound does not wait for the pictures
    player?.port.postMessage(data, [data]);
    return;
  }
  last = last.then(() => typeof data === 'string' ? told(data) : draw(data)).catch(error => console.error(error));
};
socket.onclose = () => last.then(() => { say.textContent = ended || 'The connection was lost. Reload the page to connect again.'; });

let resizing = 0;
const size = () => send(`z ${Math.max(200, innerWidth)} ${Math.max(200, innerHeight)}`);
socket.onopen = () => {
  size();
  listen();
};
addEventListener('resize', () => {
  clearTimeout(resizing);
  resizing = setTimeout(size, 150);
});

// ---- the mouse ----

// The browser's bits are left, right, middle, as the session's are.
let at = '';
function pointer(event) {
  const line = `m ${Math.round(event.offsetX)} ${Math.round(event.offsetY)} ${event.buttons & 7}`;
  if (line !== at) send(at = line);
}
for (const type of ['pointermove', 'pointerdown', 'pointerup']) canvas.addEventListener(type, event => {
  if (type === 'pointerdown') {
    canvas.setPointerCapture(event.pointerId);
    keys.style.left = event.clientX + 'px';
    keys.style.top = event.clientY + 'px';
  }
  pointer(event);
});
canvas.addEventListener('mousedown', event => {
  event.preventDefault();  // it would take the focus away again
  keys.focus({preventScroll: true});
});
canvas.addEventListener('contextmenu', event => event.preventDefault());
const kStep = [1, 40, 800];  // a wheel turns by pixels, lines or pages
let turned = {w: 0, h: 0};
canvas.addEventListener('wheel', event => {
  event.preventDefault();
  for (const [line, delta] of [['w', -event.deltaY], ['h', event.deltaX]]) {
    turned[line] += delta * kStep[event.deltaMode] * 1.2;
    const whole = Math.trunc(turned[line]);
    turned[line] -= whole;
    if (whole) send(`${line} ${Math.max(-9999, Math.min(9999, whole))}`);
  }
}, {passive: false});

// ---- the keyboard ----

const kCodes = {
  Backspace: 8, Tab: 9, Enter: 13, Pause: 19, CapsLock: 20, Escape: 27, Space: 32, PageUp: 33, PageDown: 34, End: 35, Home: 36,
  ArrowLeft: 37, ArrowUp: 38, ArrowRight: 39, ArrowDown: 40, PrintScreen: 44, Insert: 45, Delete: 46, MetaLeft: 91, MetaRight: 92,
  ContextMenu: 93, NumpadMultiply: 106, NumpadAdd: 107, NumpadSubtract: 109, NumpadDecimal: 110, NumpadDivide: 111, NumpadEnter: 13,
  NumLock: 144, ScrollLock: 145, ShiftLeft: 160, ShiftRight: 161, ControlLeft: 162, ControlRight: 163, AltLeft: 164, AltRight: 165,
  Semicolon: 186, Equal: 187, Comma: 188, Minus: 189, Period: 190, Slash: 191, Backquote: 192, BracketLeft: 219, Backslash: 220,
  BracketRight: 221, Quote: 222, IntlBackslash: 226,
};
function key(code) {
  let part;
  if ((part = /^Key([A-Z])$/.exec(code))) return part[1].charCodeAt(0);
  if ((part = /^Digit(\d)$/.exec(code))) return 48 + Number(part[1]);
  if ((part = /^Numpad(\d)$/.exec(code))) return 96 + Number(part[1]);
  if ((part = /^F(\d\d?)$/.exec(code))) return 111 + Number(part[1]);
  return kCodes[code];
}
// What the session's keyboard, a US one, types with a key. Another layout's characters are sent as they are.
const kPlain = {Semicolon: ';:', Equal: '=+', Comma: ',<', Minus: '-_', Period: '.>', Slash: '/?', Backquote: '`~', BracketLeft: '[{',
                Backslash: '\\|', BracketRight: ']}', Quote: '\'"', Space: '  '};
function same(event) {
  const letter = /^Key([A-Z])$/.exec(event.code), digit = /^Digit(\d)$/.exec(event.code);
  if (letter) return event.key.toUpperCase() === letter[1];
  if (digit) return event.key === (event.shiftKey ? ')!@#$%^&*(' : '0123456789')[digit[1]];
  const pair = kPlain[event.code];
  return !pair || event.key === pair[event.shiftKey ? 1 : 0];
}

const down = new Set();
keys.addEventListener('keydown', event => {
  if (event.isComposing || event.key === 'Process') return;  // an input method has it
  const shortcut = event.ctrlKey || event.altKey || event.metaKey;
  if (event.ctrlKey && event.code === 'KeyV' && !event.altKey) return;  // the text comes first: see paste
  if (event.key.length === 1 && !shortcut && !same(event)) return;  // it comes as input
  const vk = key(event.code);
  if (!vk) return;
  event.preventDefault();
  down.add(vk);
  send(`k ${vk} 1`);
});
keys.addEventListener('keyup', event => {
  const vk = key(event.code);
  if (down.delete(vk)) send(`k ${vk} 0`);
});
addEventListener('blur', () => {
  for (const vk of down) send(`k ${vk} 0`);
  down.clear();
});
function typed() {
  const text = keys.value.replace(/\r?\n/g, ' ');
  keys.value = '';
  if (text) send('t ' + text);
}
keys.addEventListener('input', event => { if (!event.isComposing) typed(); });
keys.addEventListener('compositionend', typed);
keys.addEventListener('paste', event => {
  event.preventDefault();
  const text = event.clipboardData.getData('text/plain').replace(/\r/g, '');
  if (text) send('p ' + text.replace(/\\/g, '\\\\').replace(/\n/g, '\\n').slice(0, 300000));
  send('k 86 1');
  send('k 86 0');
});
keys.focus();
