// The desktop in the browser: gateway.py has what goes over the wire.
'use strict';

const version = new URL(document.currentScript.src).search;  // for the scripts that this one loads: gateway.py, VERSION
const canvas = document.getElementById('screen');
const keys = document.getElementById('keys');
const say = document.getElementById('say');
say.textContent = text('Connecting …', '正在连接…');
const paint = canvas.getContext('2d');
const socket = new WebSocket(location.origin.replace(/^http/, 'ws') + (app ? app.address : '/session')), base = location.origin.replace(/^http/, 'ws');
socket.binaryType = 'arraybuffer';

// Where a packet is lost, a connection stops until that was sent again. So to a server far away there is a second one, and what is
// small goes over both, with its number: whatever comes first counts (gateway.py, Twin).
let twin = null, name = '', sent = 0, came = 0, expected = 0;
const early = new Map();  // what came before others that are still on the way
const kSmall = 4096, kFarAway = 30;
function send(line) {
  if (socket.readyState !== WebSocket.OPEN) return;
  socket.send(line);
  if (line.length < kSmall) {
    if (twin?.readyState === WebSocket.OPEN) twin.send(`${sent} ${line}`);
    udp.small(`${sent} ${line}`);
  }
  ++sent;
}
let last_heard = performance.now(), picture_heard = last_heard;  // over TCP; over the connection that pictures come over
function arrived_as(number, data) {
  if (number < expected || early.has(number)) return;
  early.set(number, data);
  for (; early.has(expected); ++expected) {
    const next = early.get(expected);
    early.delete(expected);
    received(next);
  }
}
function open_twin() {
  if (twin || !name || !(udp.up || window.webntLine?.away > kFarAway)) return;  // with UDP, how far TCP has to go is not known
  const mine = twin = new WebSocket(`${base}/twin/${name}`);
  mine.binaryType = 'arraybuffer';
  mine.onmessage = ({data}) => {  // its number, and whether it is text
    last_heard = performance.now();
    here += data.byteLength;
    const head = new DataView(data), body = data.slice(5);
    arrived_as(head.getUint32(0, true), head.getUint8(4) ? new TextDecoder().decode(body) : body);
  };
  mine.onclose = () => { if (twin === mine) setTimeout(() => { twin = null; }, 2000); };  // opened again with the next answer
}

// ---- the picture ----

async function inflate(bytes) {
  const stream = new Blob([bytes]).stream().pipeThrough(new DecompressionStream('deflate'));
  return new Uint8ClampedArray(await new Response(stream).arrayBuffer());
}

let next = [];      // what is to change together with the next picture of the desktop
let screen = null;  // the size it is to have when the first picture of that size is there: until then the old one stays

// How much is seen of what is behind is in the fourth byte. The colours are multiplied already, which a canvas does itself.
function colour(p) {
  const a = 255 - (p >>> 24);
  if (a === 255) return 0xff000000 | (p & 0xff) << 16 | p & 0xff00 | p >>> 16 & 0xff;
  if (!a) return 0;
  return a << 24 | Math.min(255, (p & 0xff) * 255 / a) << 16 | Math.min(255, (p >>> 8 & 0xff) * 255 / a) << 8 | Math.min(255, (p >>> 16 & 0xff) * 255 / a);
}

const kTile = 64;
// Tiles that were on the desktop and may come again (pictures.cpp: kKept), in memory only.
const kKeptAcross = 32, kKeptDown = 64;
let store = null;
function stored(place) { return [place % kKeptAcross * kTile, Math.floor(place / kKeptAcross) * kTile, kTile, kTile]; }

// There are browsers, on phones, whose canvas is empty where it was painted onto itself, or from another one. So what moves goes
// through a sheet of its own, and what was painted like that is looked at when no more comes. Should it be empty, all of the
// picture is asked for again, and from then on pixels are taken by themselves, which is slower.
let aside = null, by_pixels = false, painted = [], look = 0;
function move(all) {  // x, y, width, height, and where it goes to, each
  if (by_pixels) {
    for (const [one, to] of all.map(([x, y, w, h, ...to]) => [paint.getImageData(x, y, w, h), to])) paint.putImageData(one, ...to);
    return;
  }
  aside ??= document.createElement('canvas').getContext('2d');
  if (aside.canvas.width !== canvas.width || aside.canvas.height !== canvas.height) aside.canvas.width = canvas.width, aside.canvas.height = canvas.height;
  for (const [x, y, w, h] of all) {
    aside.clearRect(x, y, w, h);
    aside.drawImage(canvas, x, y, w, h, x, y, w, h);
  }
  for (const [x, y, w, h, left, top] of all) {
    paint.clearRect(left, top, w, h);
    paint.drawImage(aside.canvas, x, y, w, h, left, top, w, h);
    painted.push([left, top, w, h]);
  }
}
const kLook = 8;  // one pixel of so many, across and down
const glance_at = new OffscreenCanvas(1, 1).getContext('2d', {willReadFrequently: true});
function look_at_painted() {
  const all = painted;
  painted = [];
  if (by_pixels || shown || !all.length) return;
  const width = glance_at.canvas.width = Math.ceil(canvas.width / kLook), height = glance_at.canvas.height = Math.ceil(canvas.height / kLook);
  glance_at.imageSmoothingEnabled = false;
  glance_at.drawImage(canvas, 0, 0, width * kLook, height * kLook, 0, 0, width, height);
  const {data} = glance_at.getImageData(0, 0, width, height);
  // Where programs draw with the GPU it is to be empty.
  const open = [];
  for (let i = 0; i + 16 <= onDesktop.length; i += 16) open.push(onDesktop.slice(i + 12, i + 16));
  // Small ones may have none of those pixels in them: all of theirs are looked at.
  const small = ([, , w, h]) => w < 2 * kLook || w * h < 16 * kLook * kLook, narrow = new Map();  // by where they are across
  for (const one of all) if (small(one)) narrow.set(`${one[0]} ${one[2]}`, [...narrow.get(`${one[0]} ${one[2]}`) ?? [], one]);
  const lost_small = () => [...narrow.values()].some(those => {
    const [x, , w] = those[0], top = Math.min(...those.map(t => t[1])), bottom = Math.min(canvas.height, Math.max(...those.map(t => t[1] + t[3])));
    if (bottom <= top) return false;
    glance_at.canvas.width = w, glance_at.canvas.height = bottom - top;
    glance_at.drawImage(canvas, x, top, w, bottom - top, 0, 0, w, bottom - top);
    const {data} = glance_at.getImageData(0, 0, w, bottom - top);
    return those.some(([, y, , h]) => {
      let empty = 0, seen = 0;
      for (let j = y; j < Math.min(y + h, bottom); ++j) for (let i = 0; i < w; ++i)
        if (++seen && !data[((j - top) * w + i) * 4 + 3] && !open.some(([l, t, r, b]) => x + i >= l && x + i < r && j >= t && j < b)) ++empty;
      return empty > 3 * kLook && empty * 4 > seen;
    });
  });
  // A few pixels may be meant to be empty anywhere.
  const lost = all.some(one => {
    const [x, y, w, h] = one;
    if (small(one)) return false;
    let empty = 0, seen = 0;
    for (let j = Math.ceil(y / kLook); (j + 1) * kLook <= Math.min(y + h, canvas.height); ++j)
      for (let i = Math.ceil(x / kLook); (i + 1) * kLook <= Math.min(x + w, canvas.width); ++i)
        if (++seen && !data[(j * width + i) * 4 + 3] && !open.some(([l, t, r, b]) => (i + 1) * kLook > l && i * kLook < r && (j + 1) * kLook > t && j * kLook < b)) ++empty;
    return empty > 3 && empty * 4 > seen;
  }) || lost_small();
  if (!lost) return;
  console.warn('the canvas has lost what was painted from another one');
  document.documentElement.dataset.bypixels = by_pixels = true;
  store = null;
  send('n');
}

// What programs have drawn, where the server says that instead of the pixels: pictures.cpp, pack_commands(). Returns what draws it, and the
// tiles it is in. Characters are kept, in memory only.
let letters = [];
function commands_of(bytes) {
  const data = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const columns = Math.ceil((screen?.[0] ?? canvas.width) / kTile), rows = Math.ceil((screen?.[1] ?? canvas.height) / kTile);
  const count = data.getUint16(0, true), fresh = data.getUint16(2, true), active = i => bytes[8 + (i >> 3)] >> (i & 7) & 1;
  if (data.getUint16(4, true)) letters = [];
  let at = 8 + Math.ceil(columns * rows / 8);
  const u8 = () => bytes[at++], u16 = () => (at += 2, data.getUint16(at - 2, true)), i16 = () => (at += 2, data.getInt16(at - 2, true)), u32 = () => (at += 4, data.getUint32(at - 4, true));
  for (let i = 0; i < fresh; ++i) {
    const width = u8(), height = u8(), left = i16(), top = i16();
    letters.push({width, height, left, top, alpha: bytes.slice(at, at += width * height)});
  }
  function pieces([l, t, r, b]) {
    const all = [];
    for (let row = Math.floor(t / kTile); row * kTile < b; ++row)
      for (let column = Math.floor(l / kTile); column * kTile < r; ++column) {
        const first = column;
        while (column * kTile < r && active(row * columns + column)) ++column;
        if (column > first) all.push([Math.max(l, first * kTile), Math.max(t, row * kTile), Math.min(r, column * kTile), Math.min(b, (row + 1) * kTile)]);
      }
    return all;
  }
  const all = [];
  for (let i = 0; i < count; ++i) {
    const kind = u8(), box = [u16(), u16(), u16(), u16()], where = pieces(box);
    if (kind === 3) {
      const dx = i16(), dy = i16();
      all.push(() => move(where.map(([l, t, r, b]) => [l - dx, t - dy, r - l, b - t, l, t])));
      continue;
    }
    const ink = u32();
    if (kind === 1) {
      const style = `#${ink.toString(16).padStart(6, '0')}`;
      all.push(() => {
        paint.fillStyle = style;
        for (const [l, t, r, b] of where) paint.fillRect(l, t, r - l, b - t);
      });
      continue;
    }
    const under = u32(), length = u16(), baseline = i16(), numbers = Array.from({length}, u16), [left, top, right, bottom] = box;
    const image = new ImageData(right - left, bottom - top), to = new Uint32Array(image.data.buffer).fill(colour(under));
    const [red, green, blue] = [ink >> 16, ink >> 8 & 255, ink & 255], full = colour(ink);
    let pen = 0;
    for (const number of numbers) {
      pen += i16();
      const g = letters[number], x0 = pen + g.left - left, y0 = baseline - g.top - top;
      for (let y = Math.max(0, -y0); y < Math.min(g.height, image.height - y0); ++y)
        for (let x = Math.max(0, -x0); x < Math.min(g.width, image.width - x0); ++x) {
          const a = g.alpha[y * g.width + x];
          if (!a) continue;
          const n = (y + y0) * image.width + x + x0, p = to[n];  // as the canvas has them: red is lowest
          to[n] = a >= 250 ? full : (0xff000000 | Math.floor((blue * a + (p >>> 16 & 255) * (255 - a)) / 255) << 16 |
                                     Math.floor((green * a + (p >>> 8 & 255) * (255 - a)) / 255) << 8 | Math.floor((red * a + (p & 255) * (255 - a)) / 255)) >>> 0;
        }
    }
    all.push(() => { for (const [l, t, r, b] of where) paint.putImageData(image, left, top, l - left, t - top, r - l, b - t); });
  }
  const tiles = [];
  for (let i = 0; i < columns * rows; ++i) if (active(i)) tiles.push([i % columns * kTile, Math.floor(i / columns) * kTile, kTile * kTile]);
  document.documentElement.dataset.commands = Number(document.documentElement.dataset.commands || 0) + count;
  return [() => { for (const one of all) one(); }, tiles];
}

// Only what is new, as web/native/pictures.cpp packs it. Returns what paints it, all at once.
async function changes(data) {
  const [, moves, keeps1, photos, across, shows] = new Uint16Array(data, 0, 6), keeps = keeps1 - 1, [plain, jpeg, said] = new Uint32Array(data, 12, 3);
  const places = new Uint16Array(data, 24, moves * 5 + photos * 2 + (keeps + shows) * 3), at = 24 + places.byteLength;
  const [pixels, photo] = await Promise.all([
    plain ? inflate(new Uint8Array(data, at, plain)) : null,
    jpeg ? createImageBitmap(new Blob([new Uint8Array(data, at + plain, jpeg)], {type: 'image/jpeg'})) : null]);
  const tiles = [], [carry_out, drawn] = said ? commands_of(new Uint8Array(pixels.buffer, 0, said)) : [null, []];
  if (pixels) {
    const bytes = new Uint8Array(pixels.buffer), words = new Uint16Array(pixels.buffer), whole = new Uint32Array(pixels.buffer);
    const palette = new Uint32Array(256);
    let count = 0;
    for (let i = said; i < bytes.length;) {
      const [column, row, , , added, how] = words.subarray(i / 2, i / 2 + 6), [x, y, width, height] = bytes.subarray(i + 4, i + 8);
      const image = new ImageData(width, height), to = new Uint32Array(image.data.buffer);
      i += 12;
      if (how === 256) {
        for (let n = 0; n < to.length; ++n) to[n] = colour(whole[i / 4 + n]);
        i += to.length * 4;
      } else {
        if (how) count = 0;
        for (let n = 0; n < added; ++n, i += 4) palette[count++] = colour(whole[i / 4]);
        for (let n = 0; n < to.length; ++n) to[n] = palette[bytes[i + n]];
        i += to.length + 3 & ~3;
      }
      tiles.push([image, column * kTile + x, row * kTile + y]);
    }
  }
  return () => {
    const kept = moves * 5 + photos * 2, shown = kept + keeps * 3;
    if (keeps && !store) {
      const sheet = document.createElement('canvas');
      sheet.width = kKeptAcross * kTile;
      sheet.height = kKeptDown * kTile;
      store = sheet.getContext('2d', {willReadFrequently: by_pixels});
      sheet.addEventListener('contextrestored', () => send('n'));
    }
    for (let i = kept; i < shown; i += 3) {
      const to = stored(places[i + 2]);
      if (by_pixels) {
        store.putImageData(paint.getImageData(places[i] * kTile, places[i + 1] * kTile, kTile, kTile), to[0], to[1]);
        continue;
      }
      store.clearRect(...to);
      store.drawImage(canvas, places[i] * kTile, places[i + 1] * kTile, kTile, kTile, ...to);
    }
    if (moves) {  // all of them go equally far
      move(Array.from({length: moves}, (_, i) => places.subarray(i * 5, i * 5 + 5)).map(([x, y, w, h, to]) => [x, y, w, h, x, to]));
      let [l, t, r, b] = [1e9, 1e9, 0, 0];
      for (let i = 0; i < moves * 5; i += 5) {
        const [x, y, width, height, to] = places.subarray(i, i + 5);
        l = Math.min(l, x), t = Math.min(t, y, to), r = Math.max(r, x + width), b = Math.max(b, Math.max(y, to) + height);
      }
      ahead.moved(places[4] - places[1], [l, t, r, b]);
    }
    carry_out?.();
    const wide = photo ? photo.width / across : 0;  // of a tile in there: on a slow line there are fewer pixels
    // Enlarged, a tile must not take colours from what is next to it in there but not on the screen. A rectangle has all in its place.
    const at_photo = i => [places[moves * 5 + i * 2], places[moves * 5 + i * 2 + 1]], [left, top] = photos ? at_photo(0) : [];
    const whole = photos % across === 0 && Array.from({length: photos}, (_, i) => at_photo(i)).every(([x, y], i) => x === left + i % across && y === top + Math.floor(i / across));
    const edge = wide < kTile ? 0.5 : 0;
    if (photos && whole) paint.drawImage(photo, left * kTile, top * kTile, across * kTile, photos / across * kTile);
    for (let i = 0; i < photos && !whole; ++i) {
      const x = places[moves * 5 + i * 2] * kTile, y = places[moves * 5 + i * 2 + 1] * kTile;
      paint.drawImage(photo, i % across * wide + edge, Math.floor(i / across) * wide + edge, wide - 2 * edge, wide - 2 * edge, x, y, kTile, kTile);
    }
    photo?.close();
    for (const [image, x, y] of tiles) paint.putImageData(image, x, y);
    const again = [];
    for (let i = shown; i < shown + shows * 3; i += 3) {
      const x = places[i] * kTile, y = places[i + 1] * kTile;
      if (by_pixels) {
        paint.putImageData(store.getImageData(...stored(places[i + 2])), x, y);
      } else {
        paint.clearRect(x, y, kTile, kTile);
        paint.drawImage(store.canvas, ...stored(places[i + 2]), x, y, kTile, kTile);
        painted.push([x, y, kTile, kTile]);
      }
      again.push([x, y, kTile * kTile]);
    }
    clearTimeout(look);
    if (painted.length > 500) look_at_painted();
    else if (painted.length) look = setTimeout(look_at_painted, 200);
    if (!moves) ahead.redrawn([...again, ...drawn, ...tiles.map(([image, x, y]) => [x, y, image.width * image.height]),
                               ...Array.from({length: photos}, (_, i) => [places[i * 2] * kTile, places[i * 2 + 1] * kTile, kTile * kTile])]);
  };
}

// The desktop's picture, or that of the window that is dragged: a part of it, packed as it is.
async function part_of(data) {
  const [x, y, width, height, rows, kind] = new Uint16Array(data, 0, 6), strips = kind & 0x7fff;
  let at = 12 + strips * 4;
  const parts = await Promise.all([...new Uint32Array(data, 12, strips)].map(async length => {
    const pixels = await inflate(new Uint8Array(data, (at += length) - length, length));
    const all = new Uint32Array(pixels.buffer);
    for (let i = 0; i < all.length; ++i) all[i] = colour(all[i]);
    return new ImageData(pixels, width);
  }));
  const lifted = kind !== strips;
  return [() => parts.forEach((part, i) => (lifted ? lift?.paint : paint)?.putImageData(part, x, y + i * rows)), lifted];
}

async function draw(data) {
  const [show, lifted] = new Uint16Array(data, 0, 1)[0] === 65535 ? [await changes(data)] : await part_of(data);
  // All at once from here on, so that the browser never shows a part of it.
  if (lifted) {
    show();
    send('a');
    return;
  }
  if (next.length) ahead.remember();
  if (screen) {
    painted = [];
    canvas.width = screen[0];
    canvas.height = screen[1];
    canvas.style.width = screen[0] / scale + 'px';
    canvas.style.height = screen[1] / scale + 'px';
    say.textContent = '';
    screen = null;
    adopt();
    app?.sized(canvas.width / scale, canvas.height / scale);
  }
  show();
  if (next.length) {
    for (const change of next) change();
    next = [];
    arrange();
  }
  ahead.drawn();
  counted('desktop');
  document.documentElement.dataset.pictures = Number(document.documentElement.dataset.pictures || 0) + 1;
  send('a');
}

// ---- what programs draw with this computer's GPU ----
// Each has a worker (gpu.js), which draws into canvases behind the desktop's.

const gpus = new Map();
const layers = new Map();  // by name: {canvas, gpu}
const behind = document.getElementById('behind');

function kept([gpu, surface, picture, serial, width, height, ...parts]) {
  const when = parts.length % 4 ? parts.pop() : undefined;  // it was presented, by the server's clock
  gpus.get(gpu)?.postMessage(width ? {kept: true, surface, picture, serial, width, height, when, parts: parts.flatMap((_, i) => i % 4 ? [] : [parts.slice(i, i + 4)])} : {gone: surface});
}

// All that is to be seen now, from the back to the front: behind the desktop, and behind the window that is dragged.
let onDesktop = [], onLift = [];
let shows = 0;  // canvases that there have been
function arrange() {
  const old = new Map(layers), all = [];
  const take = (one, test) => {
    if (one.layer) return;
    const [name, layer] = [...old].find(([, l]) => l.gpu === one.gpu && test(l)) ?? [];
    if (layer) old.delete(name), Object.assign(one, {name, layer});
  };
  const drawer = gpu => gpus.get(gpu) ?? app?.elsewhere(gpu);  // what draws it is here, or in another tab
  for (const [numbers, box] of [[onDesktop, behind], [shown ? onLift : [], shown?.behind]]) for (let i = 0; i + 16 <= numbers.length; i += 16) {
    const [gpu, surface, opaque, opacity, sx, sy, sw, sh, dx, dy, dw, dh, l, t, r, b] = numbers.slice(i, i + 16);
    if (!drawer(gpu) || !(sw > 0 && sh > 0 && dw > 0 && dh > 0)) continue;
    const x = Math.floor(sx), y = Math.floor(sy), width = Math.ceil(sx + sw) - x, height = Math.ceil(sy + sh) - y;
    // The canvas has a pixel for each of the surface's; from there to the page.
    const kx = dw / sw, ky = dh / sh;
    all.push({place: box === behind && ahead.holder(i / 16) || box, gpu, surface, opaque, opacity, x, y, width, height, kx, ky,
              left: dx + (x - sx) * kx, top: dy + (y - sy) * ky, clip: [l, t, r, b]});
  }
  // Programs often put another surface where one was. It gets the same canvas, which goes on showing the old one until the worker
  // has the new one: it hears of that later than we do when it has much to draw.
  const size = ([l, t, r, b]) => Math.max(0, r - l) * Math.max(0, b - t);
  const shared = (p, q) => size([Math.max(p[0], q[0]), Math.max(p[1], q[1]), Math.min(p[2], q[2]), Math.min(p[3], q[3])]);
  for (const one of all) take(one, l => l.surface === one.surface);
  for (const one of all) take(one, l => l.width === one.width && l.height === one.height && l.left === one.left && l.top === one.top);
  for (const one of all) take(one, l => shared(l.clip, one.clip) * 2 > Math.max(size(l.clip), size(one.clip)));
  all.forEach(({name, layer, place, gpu, surface, opaque, opacity, x, y, width, height, kx, ky, left, top, clip}, order) => {
    if (!layer) layers.set(name = `${gpu} ${++shows}`, layer = {canvas: document.createElement('canvas'), gpu});
    const message = {show: name, surface, x, y, width, height, opaque: opaque === 1}, state = JSON.stringify(message);
    if (!layer.state) message.canvas = layer.canvas.transferControlToOffscreen();
    if (layer.canvas.parentNode !== place) place.append(layer.canvas);
    if (layer.state !== state) drawer(gpu).postMessage(message, message.canvas ? [message.canvas] : []);
    const style = layer.canvas.style, [l, t, r, b] = clip;
    style.zIndex = order;
    style.opacity = opacity / 256;
    style.width = width * kx / scale + 'px';
    style.height = height * ky / scale + 'px';
    style.left = left / scale + 'px';
    style.top = top / scale + 'px';
    style.clipPath = `inset(${(t - top) / scale}px ${(left + width * kx - r) / scale}px ${(top + height * ky - b) / scale}px ${(l - left) / scale}px)`;
    Object.assign(layer, {state, surface, width, height, place, clip, left, top, kx, ky});
  });
  for (const [name, layer] of old) drop(name, layer);
}
function drop(name, layer) {
  (gpus.get(layer.gpu) ?? app?.elsewhere(layer.gpu))?.postMessage({hide: name});
  layer.canvas.remove();
  layers.delete(name);
}

// ---- a window that is dragged ----
// The desktop's picture is without it. Its own stays here and goes where the pointer is, without asking the server, which is as
// far behind as the connection is long.

const over = document.getElementById('lift');
let lift = null;    // the newest one, whose picture comes
let shown = null;   // the one that is seen
let held = null;    // where the pointer has it, or had it last

function announced([number, width, height]) {
  const canvas = document.createElement('canvas'), box = document.createElement('div'), under = document.createElement('div');
  canvas.width = width;
  canvas.height = height;
  canvas.style.width = width / scale + 'px';
  canvas.style.height = height / scale + 'px';
  box.append(under, canvas);
  lift = {number, box, behind: under, paint: canvas.getContext('2d')};
  ahead.confirmed();
}

function lifted([number, ...place]) {
  if (number !== (shown?.number ?? 0)) {
    shown?.box.remove();
    if (lift === shown) lift = null;
    shown = number && lift?.number === number ? lift : null;
    if (shown) over.append(shown.box);
    ahead.arrived();
  }
  if (!shown) return;
  shown.place = place;
  const front = place.slice(7);
  let path = '';
  for (let i = 0; i + 4 <= front.length; i += 4) {
    const [l, t, r, b] = front.slice(i, i + 4).map(n => n / scale);
    path += `M${l} ${t}H${r}V${b}H${l}Z`;
  }
  // All of the screen without what is in front of the window: those parts, none of which overlap, turn the other way round.
  over.style.clipPath = path ? `path("M-9999 -9999V99999H99999V-9999Z${path}")` : '';
  follow();
}

function follow() {
  if (!shown) return;
  const [x, y, follows, fromX, fromY, top, bottom] = shown.place;
  const [left, high] = follows && held ? [held[0] + fromX, Math.min(bottom, Math.max(top, held[1] + fromY))] : [x, y];
  shown.box.style.transform = `translate(${left / scale}px, ${high / scale}px)`;
}

let ways;  // to get pictures of videos (gpu.js): the first worker has found out for all
function program(number) {
  const address = `${base}/gpu/${number}?by=${name}`, worker = new Worker(`/gpu.js${version}`, {name: `gpu ${number}`});
  worker.postMessage({address, ways, tabs: !!app});
  if (webntWays.pictures.late === false) worker.postMessage({loose: true});
  if (app) {  // what it was thought that another tab draws
    for (const [name, layer] of [...layers]) if (layer.gpu === Number(number)) drop(name, layer);
    app.stay_awake(worker);
  }
  gpus.set(Number(number), worker);
  drawing.add(worker);
  worker.addEventListener('message', ({data}) => {
    if (data === 'shown') counted(number);
    if (data.ways) ways = data.ways;
    if (data.lost) ++losses.times, losses.why = data.lost, say_who_draws();
    if (data !== 'ended') return;
    drawing.delete(worker);
    say_who_draws();
  });
  say_who_draws();
  if (app) arrange();
}

// For the ball over the desktop (web/ui/Ball.vue): why the graphics card does not draw, or for how many programs it does.
let card = 'asking';
const drawing = new Set();
const losses = {times: 0, why: ''};  // of the graphics card, by itself: when the browser ran out of memory for example
function say_who_draws(now = card) {
  card = now;
  window.webntCard = {card, programs: drawing.size || (app?.helped ? 1 : 0), losses};
  dispatchEvent(new Event('webnt-card'));
}

// How many pictures there were in the last second, of the desktop or of the program that had the most.
const pictures = new Map();
const counted = who => pictures.set(who, (pictures.get(who) ?? 0) + 1);
setInterval(() => {
  dispatchEvent(new CustomEvent('webnt-fps', {detail: Math.max(0, ...pictures.values())}));
  pictures.clear();
}, 1000);

// The numbers of the system's pointers (IDC_*); 0 is none.
const kPointers = {0: 'none', 32513: 'text', 32514: 'wait', 32515: 'crosshair', 32642: 'nwse-resize', 32643: 'nesw-resize', 32644: 'ew-resize',
                   32645: 'ns-resize', 32646: 'move', 32648: 'not-allowed', 32649: 'pointer', 32650: 'progress', 32651: 'help'};
// How far away the server is, and how busy: for the ball, too. The quickest answer lately, as others wait behind pictures.
const answers = [];
// Phones take the pictures of pages away that are not seen. It is all to come anew then.
canvas.addEventListener('contextrestored', () => send('n'));
setInterval(() => { if (!document.hidden) send(`e ${Math.round(performance.now())}`); }, 2000);
// What has come is counted here, over all the connections; only what goes to the GPU (/gpu, packed on the way) is counted by the server.
let here = 0;
let arrived = null, rate = 0;  // how many bytes there had been at the last answer, and when it came; bytes a second since
function answered(then, busy, gpu) {
  const bytes = here + gpu;
  const now = performance.now();
  if (arrived && now > arrived.at) rate = Math.max(0, bytes - arrived.bytes) * 1000 / (now - arrived.at);
  arrived = {bytes, at: now};
  answers.push(Math.round(performance.now()) - then);
  if (answers.length > 5) answers.shift();
  window.webntLine = {away: Math.min(...answers), busy, rate};
  dispatchEvent(new Event('webnt-line'));
  open_twin();
}

let ended = '', restarting = false, off = false;

// Windows draws each pixel of this screen, whatever that is: a phone's, a monitor's, one that the window was moved to. What it is
// asked for is `sharp`; `scale` is that of the picture that is seen, how many of its pixels are in one of the page's.
const kMost = 3840, kMostPixels = 3840 * 2160;  // more is enlarged by the browser; as in host.hpp
const asked_scale = Number(new URLSearchParams(location.search).get('scale')) / 100;  // for a slow server: 100 is a pixel for each of the page's
let scale = 1, sharp = 1;
// Where data costs money: fewer pixels on screens that have many, and fewer pictures a second (gateway.py). Kept in this browser.
let saving = false;
try { saving = localStorage.getItem('dockernt-saving') === '1'; } catch { /* there is no storage */ }
const kSavingScale = 1.5;
window.webntSaving = {
  get on() { return saving; },
  turn(on) {
    saving = on;
    try { localStorage.setItem('dockernt-saving', on ? '1' : '0'); } catch { /* there is no storage */ }
    send(`l ${on ? 1 : 0}`);
    size();
  },
};
function sharpest() {
  const wanted = asked_scale >= 0.5 && asked_scale <= 5 ? asked_scale : devicePixelRatio || 1;
  return Math.min(wanted, saving ? kSavingScale : Infinity, kMost / innerWidth, kMost / innerHeight, Math.sqrt(kMostPixels / (innerWidth * innerHeight)));
}
function adopt() {
  window.webntScreen = `${canvas.width} × ${canvas.height}, ${Math.round(sharp * 100)}%`;
  dispatchEvent(new Event('webnt-screen'));
  // Where a sharper screen was asked for and one with no more pixels than the page's own came, it is shown as large as
  // the page: at the scale that was asked for, it would be a small picture in a corner.
  const small = sharp > 1.2 && canvas.width <= innerWidth * 1.02 && canvas.height <= innerHeight * 1.02;
  const next = small ? Math.max(canvas.width / innerWidth, canvas.height / innerHeight) : sharp;
  if (small && again < 5) {  // and asked for again, should the line that did have been lost
    again++;
    setTimeout(size, 2000);
  }
  if (!small) again = 0;
  if (scale === next) return;
  scale = next;
  canvas.style.width = canvas.width / scale + 'px';
  canvas.style.height = canvas.height / scale + 'px';
  arrange();
  ahead.forget();
}

function told(line) {
  const rest = line.slice(2);
  switch (line[0]) {
  case 'j':
    name = rest;
    listen();
    break;
  case '~':
    udp.told(rest);
    break;
  case '^':
    udp_sound.told(rest);
    break;
  case '%':
    if (rest[0] !== 'b') udp_pictures.told(rest);
    else {
      webntWays.pictures.late = rest[2] !== '1';
      if (rest[2] === '1') for (const worker of gpus.values()) worker.postMessage({loose: true});
      dispatchEvent(new Event('webnt-line'));
    }
    break;
  case '{':
    shell.told(JSON.parse(line));
    break;
  case 'w':
    shell.told({front: Number(rest)});
    break;
  case 'e':
    answered(...rest.split(' ').map(Number));
    ahead.answered(parseInt(rest));
    break;
  case 'f':
    screen = rest.split(' ').map(Number);
    break;
  case 'g':
    program(rest);
    break;
  case 'k':
    kept(rest.split(' ').map(Number));
    break;
  case 'b':
  case 'B':
  case 'M': {
    const [later, ...numbers] = rest.split(' ').map(Number);
    const change = line[0] === 'M' ? () => lifted(numbers) : () => {
      if (line[0] === 'b') onDesktop = numbers;
      else onLift = numbers;
    };
    if (later) {
      next.push(change);
    } else {
      change();
      if (line[0] !== 'M') arrange();
    }
    break;
  }
  case 'W': {
    const [later, ...numbers] = rest.split(' ').map(Number);
    const plan = () => {
      ahead.plan(numbers);
      shell.told({plan: true});
    };
    if (later) {
      next.push(plan);
    } else {
      ahead.remember();
      plan();
    }
    break;
  }
  case 'L':
    announced(rest.split(' ').map(Number));
    break;
  case 'q':
    canvas.style.cursor = kPointers[rest] ?? 'default';
    break;
  case 'R':
    hold(rest === '1');
    break;
  case 'p':
    navigator.clipboard?.writeText(rest.replace(/\\(.)/g, (_, c) => c === 'n' ? '\n' : c)).catch(() => {});  // if the browser lets us
    break;
  case 'x':  // 1: it starts again, and this page connects anew
    if (rest === '1') restarting = true;
    else if (!restarting) ended = text('Windows has ended.', 'Windows 已结束运行。'), off = true;
    break;
  case 't':
    ended = app ? app.taken() : text('The desktop is open in another window.', '桌面已在另一个窗口中打开。');
    break;
  default:
    app?.told(line);
  }
}

// ---- for the taskbar and Start (web/ui/Taskbar.vue), which come after this ----

const shell = window.webntShell = {
  windows: [], programs: null, pins: [], tray: [], unread: 0, front: 0,  // as web/desktop/bar.py tells them
  icons: new Map(),
  told(what) {
    if (what.icon) this.icons.set(...what.icon);
    for (const name of ['windows', 'programs', 'pins', 'tray', 'unread', 'front']) if (name in what) this[name] = what[name];
    if (what.windows) for (const id of this.icons.keys()) if (!what.windows.some(w => w[0] === id)) this.icons.delete(id);
    dispatchEvent(new CustomEvent('webnt-shell', {detail: what}));
  },
  send,
  scale: () => scale,
  picture: id => ahead.picture(id),
  bring: id => ahead.bring(id),  // shows it at once, while Windows hears of it
  // Whether this computer's GPU draws it: then only the page knows all of its picture.
  drawn_here: id => !!ahead.windows.find(w => w.id === id)?.layers,
  // Whether the window in front has all of the screen, as a video or a game does.
  covered() {
    const first = ahead.windows.find(w => this.windows.some(([id]) => id === w.id));
    if (!first || !canvas.width) return false;
    const [l, t, r, b] = first.rect;
    return l <= 0 && t <= 0 && r >= canvas.width && b >= canvas.height;
  },
};

// ---- the sound ----

// It has connections and a worker (voice.js) of its own, and is played by sound.js. Browsers play nothing before the user has
// pressed something. Until then no sound is asked for.
let voice = null, heard = null;  // what the worker said last: {late: ms, rate: kilobits a second, lines}
const audio = new AudioContext({sampleRate: 48000});
audio.audioWorklet?.addModule(`/sound.js${version}`).then(() => {
  const player = new AudioWorkletNode(audio, 'player', {numberOfInputs: 0, outputChannelCount: [2]}), {port1, port2} = new MessageChannel();
  player.connect(audio.destination);
  player.port.postMessage({port: port1}, [port1]);
  voice = new Worker(`/voice.js${version}`);
  voice.onmessage = ({data}) => {
    if (data.bytes) return void (here += data.bytes);
    heard = data;
    webntWays.sound.late = data.tcp && !data.udp;  // there is a way over UDP, but the server finds it too slow, or nothing gets through
  };
  voice.postMessage({player: port2}, [port2]);
  listen();
}).catch(error => console.error(error));
const listen = () => voice?.postMessage({wanted: !!name && audio.state === 'running' && socket.readyState === WebSocket.OPEN, address: `${base}/sound/${name}`});
audio.onstatechange = listen;
for (const type of ['pointerdown', 'pointerup', 'keydown']) addEventListener(type, () => {
  if (audio.state !== 'running') audio.resume().catch(() => {});
}, {capture: true});

// One after the other: a picture that is unpacked later must not go over a newer one.
let last = Promise.resolve();
let after_all = -1;  // the number of a picture that comes here because it did not arrive over UDP
socket.onmessage = ({data}) => {
  last_heard = picture_heard = performance.now();
  here += data.byteLength ?? data.length;
  if (data === '@') return void ++came;  // it comes over UDP
  if (typeof data === 'string' && data[0] === '#') return void (after_all = Number(data.slice(1)));
  arrived_as(after_all < 0 ? came++ : after_all, data);
  after_all = -1;
};
// The ways that input and sound take, each by itself. Kept in this browser.
function chosen(link, ...names) {
  let way = null;
  try { for (const name of names) way ??= localStorage.getItem(name); } catch { /* there is no storage */ }
  if (!['auto', 'direct', 'relay', 'tcp'].includes(way)) way = 'auto';
  return {
    now: '',  // the way over UDP that there is: direct, relay or none
    late: names[0].endsWith('pictures') || undefined,  // it is there, but not taken
    get chosen() { return way; },
    get able() { return link.able; },
    get relay() { return link.relay; },
    turn(to) {
      way = to;
      try { localStorage.setItem(names[0], way); } catch { /* there is no storage */ }
      link.turn(way);
    },
    turned(up, relayed) {
      this.now = up ? relayed ? 'relay' : 'direct' : '';
      dispatchEvent(new Event('webnt-line'));
    },
  };
}
window.webntWays = {input: chosen(udp, 'dockernt-way'), sound: chosen(udp_sound, 'dockernt-way-sound', 'dockernt-way'), pictures: chosen(udp_pictures, 'dockernt-way-pictures')};
udp.ready({
  say: send,
  take(number, data, bytes) {
    here += bytes;
    arrived_as(number, data);
  },
  hear() {},
  turned: (...how) => webntWays.input.turned(...how),
});
udp_sound.ready({
  say: send,
  take() {},
  hear(data) {
    here += data.byteLength;
    voice?.postMessage({sound: data}, [data]);
  },
  turned: (...how) => webntWays.sound.turned(...how),
});
udp.turn(webntWays.input.chosen);  // nothing is said before the server has
udp_sound.turn(webntWays.sound.chosen);
udp_pictures.ready({
  say: send,
  take() {},
  hear() {},
  picture(stream, number, data) {
    here += data.byteLength;
    if (!stream) return arrived_as(number, data);
    for (const [gpu, worker] of gpus) if (gpu % 65535 + 1 === stream) worker.postMessage({part: data}, [data]);
  },
  turned: (...how) => webntWays.pictures.turned(...how),
});
udp_pictures.turn(webntWays.pictures.chosen);
function received(data) {
  last = last.then(() => typeof data === 'string' ? told(data) : draw(data)).catch(error => console.error(error));
}
let lost = false;
function closed() {
  if (lost) return;
  lost = true;
  const own = twin;
  udp.close();
  udp_sound.close();
  udp_pictures.close();
  name = '';
  listen();
  own?.close();
  last.then(async () => {
    if (app?.over) return;
    say.textContent = ended || (restarting ? text('Windows is restarting …', 'Windows 正在重启…') : text('The connection was lost. Connecting again …', '连接已断开，正在重新连接…'));
    say.classList.toggle('still', !!ended);  // nothing that one could wait for
    if (off) say.append(turnOn());
    // Windows goes on meanwhile. The page begins anew: what it had been told may no longer be so.
    // But not before what is on its way to the shared folder or from it has come (web/ui/files.js), unless the user wants that.
    if (!ended && window.webntFiles?.busy) {
      const button = document.createElement('button'), now = new Promise(done => { button.onclick = done; });
      button.id = 'turn-on';
      button.textContent = text('Connect now', '立即重新连接');
      say.textContent = text('The connection was lost. The page connects again when the files have been transferred. Doing so now would stop them.', '连接已断开。文件传完后会自动重新连接；现在就重连会中断传输。');
      say.append(button);
      await Promise.race([window.webntFiles.idle(), now]);
      button.remove();
      say.textContent = text('Connecting again …', '正在重新连接…');
    }
    for (let wait = 500; !ended; wait = Math.min(wait * 1.5, 5000)) {
      await new Promise(r => setTimeout(r, wait));
      const answer = await fetch('/state', {cache: 'no-store', signal: AbortSignal.timeout(10000)}).catch(() => null);
      if (answer?.ok || answer?.status === 401) return location.reload();
    }
  });
}
socket.onclose = closed;
// After a shut down there is nothing else that could be done to get Windows back, on a platform that only runs the image.
function turnOn() {
  const button = document.createElement('button');
  button.id = 'turn-on';
  button.textContent = text('Start Windows again', '重新启动 Windows');
  button.onclick = async () => {
    button.disabled = true;
    say.classList.remove('still');
    await fetch('/start', {method: 'POST', headers: {'X-WebNT': '1'}}).catch(() => null);
    for (;;) {
      await new Promise(r => setTimeout(r, 1000));
      const answer = await fetch('/state', {cache: 'no-store', signal: AbortSignal.timeout(10000)}).catch(() => null);
      if (answer?.ok || answer?.status === 401) return location.reload();
    }
  };
  return button;
}
// A connection that is dead often does not say so. The server answers every two seconds, unless the page is hidden. What still comes
// another way says nothing about the one for pictures: the page would wait for the next one for good.
const kDead = 15000;
let looked = performance.now();
// A phone has often lost the connection while the page was not seen, or when it changed to another network. Then it is asked at once.
const kAnswers = 4000;
function there() {
  if (document.hidden || !name || socket.readyState !== WebSocket.OPEN) return;
  const asked = performance.now();
  send(`e ${Math.round(asked)}`);
  setTimeout(() => {
    if (!document.hidden && last_heard < asked && performance.now() - asked < 2 * kDead) socket.close(), closed();
  }, Math.max(kAnswers, 3 * (window.webntLine?.away ?? 0)));
}
document.addEventListener('visibilitychange', there);
addEventListener('online', there);
setInterval(() => {
  const now = performance.now();
  if (document.hidden || now - looked > 4000) picture_heard = now;  // it was asleep, and has asked for nothing
  looked = now;
  if (name && socket.readyState === WebSocket.OPEN && now - picture_heard > kDead) socket.close(), closed();
}, 1000);

socket.onopen = () => {
  listen();
  send(`T ${Math.min(10, navigator.maxTouchPoints)}`);
};

// Programs draw with this computer's GPU when it has one. A browser that only pretends to is slower than the server.
socket.addEventListener('open', async () => {
  const wanted = new URLSearchParams(location.search).get('gpu');  // 0: never; any: also one that pretends
  const adapter = wanted === '0' ? null : await navigator.gpu?.requestAdapter({powerPreference: 'high-performance'}).catch(() => null);
  const able = adapter && (wanted === 'any' || !adapter.info?.isFallbackAdapter);
  send(able ? 'g' : 'g 0');
  say_who_draws(able ? 'ready' : wanted === '0' ? 'off' : !isSecureContext ? 'insecure' : !navigator.gpu ? 'unsupported' : 'none');
});

// How many pictures a second this screen shows, which programs then draw: at most 120, and 60 where data costs money, or while the
// server is too busy already. Told again when the window was moved to another screen.
const kFast = 120, kUsual = 60;
let hertz = 0, told_hertz = 0, busy_for = 0;
function count_pictures() {
  if (document.hidden) return;
  const times = [];
  requestAnimationFrame(function next(t) {
    times.push(t);
    if (times.length < 40) return requestAnimationFrame(next);
    const steps = times.slice(1).map((t, i) => t - times[i]).sort((a, b) => a - b);
    hertz = 1000 / steps[steps.length >> 2];  // some come late: this page is drawing
    say_hertz();
  });
}
function say_hertz() {
  const busy = window.webntLine?.busy ?? 0;
  busy_for = busy > 90 ? Math.min(busy_for + 1, 15) : Math.max(busy_for - (busy < 60 ? 0.5 : 0), 0);  // up to 2 seconds each, half a minute
  const costs = saving || navigator.connection?.type === 'cellular' || navigator.connection?.saveData;
  const slow = costs || (told_hertz > kUsual ? busy_for >= 3 : busy_for > 0);
  const now = slow || hertz < 66 ? kUsual : Math.min(kFast, Math.round(hertz / 5) * 5);
  if (hertz && now !== told_hertz) send(`H ${told_hertz = now}`);
}
socket.addEventListener('open', () => setTimeout(count_pictures, 1500));
setInterval(count_pictures, 30000);
addEventListener('webnt-line', say_hertz);

let resizing = 0, again = 0;
function size() {
  sharp = sharpest();
  const [width, height] = [innerWidth, innerHeight].map(n => Math.max(200, Math.round(n * sharp)));
  // Its DPI goes in steps of a quarter, as in Windows' settings.
  send(`z ${width} ${height} ${Math.max(96, Math.min(480, Math.round(sharp * 4) * 24))}`);
  if (!canvas.width || width === canvas.width && height === canvas.height) adopt();  // no picture of another size will come
}
const later = () => {
  clearTimeout(resizing);
  resizing = setTimeout(size, 150);
};
addEventListener('resize', later);
function wishes() {
  if (saving) send('l 1');
  told_hertz = 0;
  say_hertz();
  size();
}
socket.addEventListener('open', wishes);
// The page may get to a screen with another scale without having another size.
(function watch() {
  matchMedia(`(resolution: ${devicePixelRatio}dppx)`).addEventListener('change', () => { later(); watch(); }, {once: true});
})();

app?.start({send, listen, wishes, counted, say_who_draws});

// ---- the mouse ----

// The browser's bits are left, right, middle, as the session's are.
let at = '';
// A program holds the mouse, as games do that turn their view by it: it hides the pointer and puts it back into the middle all the time.
// Then only how far the mouse goes counts, and the browser is asked to hold it too, or it would stop at the edge of the screen.
let holds = false;
const kAgain = 1400;  // ms after Escape in which Chrome does not let it be taken again
let taking = 0, freed = 0, escaped = 0, left_over = [0, 0];
function hold(on) {
  if (holds === on) return;
  holds = on;
  document.documentElement.dataset.holds = on;
  at = '';
  left_over = [0, 0];
  if (on) take_mouse();
  else clearTimeout(taking), document.pointerLockElement === canvas && document.exitPointerLock();
}
async function take_mouse() {
  clearTimeout(taking);
  if (!holds || document.pointerLockElement || !document.hasFocus() || !matchMedia('(any-pointer: fine)').matches) return;
  const wait = freed + kAgain - performance.now();
  if (freed && wait > 0) return void (taking = setTimeout(take_mouse, wait));
  try { await canvas.requestPointerLock?.(); } catch { /* the next click asks again */ }
}
document.addEventListener('pointerlockchange', () => {
  if (document.pointerLockElement === canvas) {
    if (!holds) document.exitPointerLock();  // it has changed its mind meanwhile
    return;
  }
  freed = 0;
  if (!holds) return;
  // The user wants out. The browser has kept the Escape for itself, but it is what brings up the menu of a game.
  if (!document.hasFocus()) return;  // to another window, not out of the game
  freed = performance.now();
  if (freed - escaped > 300) send('k 27 1'), send('k 27 0');
});
function moved_by(event) {
  const by = [event.movementX, event.movementY].map((n, i) => {
    const all = (event.type === 'pointermove' ? n * scale : 0) + left_over[i], whole = Math.trunc(all);
    left_over[i] = all - whole;
    return Math.max(-9999, Math.min(9999, whole));
  });
  const line = `${by[0]} ${by[1]} ${event.buttons & 7}`;
  if (event.type !== 'pointermove' || by[0] || by[1] || line !== at) send(`R ${line}`);
  at = `0 0 ${event.buttons & 7}`;
  ahead.rest();
}
function pointer(event) {
  if (holds) {
    if (event.type === 'pointerdown') take_mouse();
    return moved_by(event);
  }
  const x = Math.round(event.offsetX * scale), y = Math.round(event.offsetY * scale), line = `m ${x} ${y} ${event.buttons & 7}`;
  if (event.buttons & 1 || event.type === 'pointerup') {
    held = [x, y];
    follow();
  }
  if (line !== at) send(at = line), ahead.rest();
  ahead.pointer(event, x, y);
}
// Fingers: each has a number from 0 to 9. What moves is told of once for a picture of the screen, all fingers together.
const fingers = new Map();  // by the browser's number: ours
const moves = new Map();
let moved_at = 0;
let first = null;           // the finger that came alone: a window goes with it as with the mouse
const kStates = {pointerdown: 1, pointermove: 2, pointerup: 3, pointercancel: 4};
function tell_moves(at) {
  if (!moves.size) return;
  at = Math.round(at);
  send(`F ${at} ${[...moves.values()].sort().join(' ')}`);
  if (moves.has(first)) ahead.finger(2, ...moves.get(first).split(' ').slice(1, 3).map(Number), at);
  moves.clear();
}
function touch(event) {
  const state = kStates[event.type], id = event.pointerId;
  if (state === 1) {
    const free = [...Array(10).keys()].find(n => ![...fingers.values()].includes(n));
    if (free === undefined) return;
    if (!fingers.size) first = id;
    fingers.set(id, free);
  }
  if (!fingers.has(id)) return;
  const on = (n, most) => Math.max(0, Math.min(most, Math.round(n)));
  const x = on(event.offsetX * scale, canvas.width - 1), y = on(event.offsetY * scale, canvas.height - 1);
  const told = [fingers.get(id), x, y, state, on(event.width * scale, 9999), on(event.height * scale, 9999), on(event.pressure * 1024, 1024)].join(' ');
  if (state === 2) {
    if (!moves.size) requestAnimationFrame(() => tell_moves(moved_at));
    moved_at = event.timeStamp;
    moves.set(id, told);
  } else {
    tell_moves(moved_at);
    send(`F ${Math.round(event.timeStamp)} ${told}`);
    if (state > 1 && id === first) ahead.finger(state, x, y, Math.round(event.timeStamp));
    else if (fingers.size > 1) ahead.rest();  // two of them do something else
  }
  if (state > 2) fingers.delete(id);
  if (id !== first) return;
  held = [x, y];
  follow();
  ahead.pointer(state === 4 ? {type: 'pointerup'} : event, x, y);
  if (state === 1) ahead.finger(1, x, y, Math.round(event.timeStamp), fingers.size === 1);
  if (state > 2) first = null;
}
for (const type of Object.keys(kStates)) canvas.addEventListener(type, event => {
  if (type === 'pointerdown') {
    if (!document.pointerLockElement) canvas.setPointerCapture(event.pointerId);  // else it throws
    keys.style.left = event.clientX + 'px';
    keys.style.top = event.clientY + 'px';
  }
  if (event.pointerType === 'touch') touch(event);
  else if (type !== 'pointercancel') pointer(event);
});
// A finger does not bring up the keyboard of a phone: that is turned on in the ball (web/ui/Ball.vue), and stays until it is put away.
let typing = false, seen_high = 0;
const quietly = touch => { keys.inputMode = touch && !typing ? 'none' : ''; };
quietly(matchMedia('(pointer: coarse)').matches);
canvas.addEventListener('pointerdown', event => quietly(event.pointerType !== 'mouse'), true);
window.webntTyping = {
  get on() { return typing; },
  turn(on) {
    typing = on;
    seen_high = 0;
    keys.blur();  // browsers look at inputMode when it gets the focus
    quietly(true);
    keys.focus({preventScroll: true});
    dispatchEvent(new Event('webnt-typing'));
  },
};
window.visualViewport?.addEventListener('resize', () => {  // put away with the phone's own button
  if (!typing) return;
  const high = visualViewport.height * visualViewport.scale, there = innerHeight - high > 100;
  if (there) seen_high = high;
  else if (seen_high) window.webntTyping.turn(false);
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
  ahead.rest();
  // It turns what the mouse is over. That may last have been in another tab, and no move tells of it when the mouse comes back to
  // where it had left this one.
  if (app && !holds) send(at = `m ${Math.round(event.offsetX * scale)} ${Math.round(event.offsetY * scale)} ${event.buttons & 7}`);
  for (const [line, delta] of [['w', -event.deltaY], ['h', event.deltaX]]) {
    turned[line] += delta * kStep[event.deltaMode] * 1.2;
    const whole = Math.trunc(turned[line]);
    turned[line] -= whole;
    if (whole) send(`${line} ${Math.max(-9999, Math.min(9999, whole))}`);
    if (whole && line === 'w' && !holds && !event.ctrlKey && !event.shiftKey) ahead.turn(whole, Math.round(event.offsetX * scale), Math.round(event.offsetY * scale));
  }
}, {passive: false});

// Pictures may wait a little, to be shown evenly (pace.js), but not for someone who does something.
let touched = 0;
for (const what of ['pointerdown', 'pointermove', 'keydown', 'input', 'wheel']) addEventListener(what, event => {
  if (!gpus.size || event.timeStamp - touched < 200 || what === 'pointermove' && !event.buttons && !holds) return;
  touched = event.timeStamp;
  for (const worker of gpus.values()) worker.postMessage({touched: true});
}, {capture: true, passive: true});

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
let alone = false;  // the Windows key, so far: Start is the page's own, and need not ask Windows
canvas.addEventListener('pointerdown', () => { alone = false; });
keys.addEventListener('keydown', event => {
  if (!event.repeat) alone = !app && event.key === 'Meta' && !down.size;
  if (event.isComposing || event.key === 'Process') return;  // an input method has it
  const shortcut = event.ctrlKey || event.altKey || event.metaKey;
  if (event.ctrlKey && event.code === 'KeyV' && !event.altKey) return;  // the text comes first: see paste
  if (event.key.length === 1 && !shortcut && !same(event)) return;  // it comes as input
  const vk = key(event.code);
  if (!vk) return;
  event.preventDefault();
  if (vk === 27) escaped = performance.now();
  down.add(vk);
  send(`k ${vk} 1`);
});
keys.addEventListener('keyup', event => {
  const vk = key(event.code), start = alone && event.key === 'Meta';
  alone = false;
  if (start) send('k 232 1'), send('k 232 0');  // no key has this number: with it Windows does not take the other for alone
  if (down.delete(vk)) send(`k ${vk} 0`);
  if (start) shell.told({menu: 1});
});
const release = () => {
  for (const vk of down) send(`k ${vk} 0`);
  down.clear();
};
addEventListener('blur', release);
keys.addEventListener('blur', release);  // Start has the keyboard now, and hears of the key that goes up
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
