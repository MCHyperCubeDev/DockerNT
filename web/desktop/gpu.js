// Draws, with this computer's GPU, what one Windows program asks Direct3D for. pntgpu (driver/webgpu/draw.cpp) has turned it into
// WebGPU's terms; this worker only carries out its lists: words of 32 bits, {what, bytes, ...}, a message for each submission.
// The answers are {1, submission}: done; {2, number, bytes...}: what was read; {3, submission, counts...}; {4, 0, text}: an error.
'use strict';

const kQueries = 4096;
const WANTED = ['depth32float-stencil8', 'bgra8unorm-storage', 'texture-compression-bc', 'float32-filterable', 'float32-blendable', 'indirect-first-instance',
  'depth-clip-control', 'clip-distances', 'rg11b10ufloat-renderable', 'dual-source-blending', 'primitive-index', 'texture-formats-tier1'];
const LIMITS = ['maxTextureDimension1D', 'maxTextureDimension2D', 'maxTextureDimension3D', 'maxTextureArrayLayers', 'maxBufferSize', 'maxUniformBufferBindingSize',
  'maxStorageBufferBindingSize', 'maxVertexBuffers', 'maxVertexAttributes', 'maxVertexBufferArrayStride', 'maxInterStageShaderVariables', 'maxColorAttachments',
  'maxColorAttachmentBytesPerSample', 'maxStorageBuffersPerShaderStage', 'maxStorageTexturesPerShaderStage', 'maxSampledTexturesPerShaderStage',
  'maxSamplersPerShaderStage', 'maxUniformBuffersPerShaderStage', 'maxDynamicUniformBuffersPerPipelineLayout', 'maxBindingsPerBindGroup',
  'maxComputeWorkgroupStorageSize', 'maxComputeInvocationsPerWorkgroup', 'maxComputeWorkgroupSizeX', 'maxComputeWorkgroupSizeY', 'maxComputeWorkgroupSizeZ'];
const VIDEO = ['vp09.00.51.08', 'avc1.640033', 'av01.0.13M.08'];  // of each Codec (driver/common/protocol.hpp)

// A picture in each, 1280x720 as phones have small ones decoded by something else: brightness and color are SAMPLE on its left and right.
const SAMPLES = ['gkmDQgBP8Cz2ADgkHBg+GABMYgxDr6R2j/jsqR0HX0jsL/w4AAAAABxnAnAPVu/hC8J1MpXqZKuUyVcpgqpTBUqCCCEAAAAAHGcCcA9W7+ELwnUylepkq5TJVymCqlMFSoIIIQAAAAAbEgbLq8CvRotCmCqlMFVJYKqSwVSleqUBBBCAEgbLq8CvRotCmCqlMFVJYKqSwVSleqUBBBCA',
  'AAAAAWdkADKscgRAUAW7ARAAAAMAEAAAAwMg8YMYRgAAAAFo6EOPLIsAAAFliIEABX/+2OfzLJSj+rCY0wuW6pcOrL3cKlA0ZQztPJepmAAAAwAAAwAAAwLJ9JRR8baDwc/qYAAkLPkMWNfpkldQAAADAoIqAMQBcwb0FVB1ghGMMETB9AswS8IfECCcw/gl8OIL0GQD/xtBaQiAf2OwN3AAHjgADdwABu4ABBcAAgWAAVkAAKaAAF8gAEFwACPYABaQAAysAAqoAAaOAAU8AAOfAALGAAGfgAFjAADdwAC0gABu4ABaQABBcAAyMAAvkAApIAAfeAAZiAAVkTU=',
  'EgAKCwAAAC1M/7Pf/5gEMjIQAI8AAACQAACADHWjDf4ZmoS2w4POsSwNHqUvdHNZAYt2s8UqwU1tUB0VLXKkbmuGQA=='];
const SAMPLE = [[79, 108, 184], [94, 174, 103]];

// The bits of a video's headers.
class Bits {
  constructor() { this.bytes = []; this.count = 0; }
  put(value, bits) {
    while (bits--) {
      if (!(this.count & 7)) this.bytes.push(0);
      this.bytes[this.count >> 3] |= (value >>> bits & 1) << (7 - (this.count++ & 7));
    }
    return this;
  }
  flags(...all) { for (const v of all) this.put(v ? 1 : 0, 1); return this; }
  ue(...all) {
    for (const v of all) { const n = 31 - Math.clz32(v + 1); this.put(0, n).put(v + 1, n + 1); }
    return this;
  }
  se(v) { return this.ue(v > 0 ? v * 2 - 1 : -v * 2); }
  // With its beginning, and without anything within that looks like one.
  unit(kind) {
    this.put(1, 1);
    const out = [0, 0, 0, 1, kind];
    let zeros = 0;
    for (const b of this.bytes) {
      if (zeros >= 2 && b < 4) out.push(3), zeros = 0;
      out.push(b);
      zeros = b ? 0 : zeros + 1;
    }
    return out;
  }
}

// H.264, whose pictures come out in the order in which they are to be seen. How many a decoder holds back for that is in the
// headers, but not in what Direct3D's drivers are told. Too many, and a program waits for a picture that never comes; too few, and
// some are lost. So it begins with none, and learns from the video: then it starts over from the last frame that needs no other.
class H264 {
  constructor(output, error, wanted) {
    this.output = output;
    this.error = error;
    this.wanted = wanted;  // whether the picture with this stamp has yet to come
    this.frames = [];      // since then: {stamp, first, params, data, order}
    this.held = 0;
    this.pause = 150;
    this.open();
  }
  get state() { return this.decoder.state; }
  open() {
    if (this.decoder && this.decoder.state !== 'closed') this.decoder.reset();
    else this.decoder = new VideoDecoder({output: this.output, error: this.error});
    this.decoder.configure({codec: VIDEO[1], optimizeForLatency: true});
    this.emptied = false;
  }
  decode(stamp, params, data) {
    const units = H264.units(data);
    const frame = {stamp, params, data, first: units.some(u => u.kind === 5), sets: new Set(units.filter(u => u.kind === 1 || u.kind === 5).map(u => u.set)), order: params[19]};
    if (!frame.first && !this.frames.length) throw new Error('it begins in the middle');
    if (frame.first && !this.frames.some(f => this.wanted(f.stamp))) this.frames = [];
    if (frame.first) this.pause = 150;
    this.frames.push(frame);
    let after = 0;  // of the pictures before it, those to be seen after it
    if (!frame.first) for (let i = this.frames.length - 2; i >= 0; --i) {
      if (this.frames[i].order > frame.order) ++after;
      if (this.frames[i].first) break;
    }
    if (after > this.held && after <= 16) this.held = after, this.again();
    else if (this.emptied && !frame.first) this.again();
    else this.emptied = false, this.give(frame);
    clearTimeout(this.timer);
  }
  again() {
    this.open();
    for (const f of this.frames) this.give(f);
  }
  give(f) {
    const headers = f.first ? this.sequence(f.params) : [];
    for (const set of f.sets) headers.push(...H264.picture(f.params, set));
    const data = new Uint8Array(headers.length + f.data.length);
    data.set(headers);
    data.set(f.data, headers.length);
    this.decoder.decode(new EncodedVideoChunk({type: f.first ? 'key' : 'delta', timestamp: f.stamp, data}));
  }
  // Somebody waits. When nothing more comes, the video has ended or stands still: all pictures are to come out. After that the
  // decoder has forgotten what it had.
  hurry() {
    clearTimeout(this.timer);
    if (this.emptied) return;
    this.timer = setTimeout(() => {
      if (this.state !== 'configured' || !this.frames.some(f => this.wanted(f.stamp))) return;
      this.emptied = true;
      this.pause = Math.min(this.pause * 2, 1200);
      this.decoder.flush().catch(() => {});
    }, this.held ? this.pause : 1200);
  }
  flush() { return this.decoder.flush(); }
  close() { clearTimeout(this.timer); this.decoder.close(); }

  static units(data) {
    const all = [];
    for (let i = 0; i + 4 < data.length; ++i) {
      if (data[i] || data[i + 1] || data[i + 2] !== 1) continue;
      const kind = data[i + 3] & 31;
      let at = (i + 4) * 8, set = 0;
      const bit = () => { const v = data[at >> 3] >> (7 - (at & 7)) & 1; ++at; return v; };
      const ue = () => { let n = 0, v = 1; while (n < 31 && at < data.length * 8 && !bit()) ++n; for (let k = 0; k < n; ++k) v = v * 2 + bit(); return v - 1; };
      if (kind === 1 || kind === 5) ue(), ue(), set = ue();  // the first block, and the kind of slice
      all.push({kind, set});
      i += 3;
    }
    return all;
  }
  sequence(p) {
    const [width, height, references, bits, frameBits, orderType, orderBits, noDelta, direct] = p;
    const kept = Math.max(references, this.held, 1), blocks = (width + 1) * (height + 1) * kept;
    const level = [[30, 8100], [31, 18000], [40, 32768], [50, 110400]].find(l => blocks <= l[1])?.[0] ?? 51;
    const b = new Bits().put(100, 8).put(0, 8).put(level, 8);  // High, which has all of the others that is used
    b.ue(0, bits >> 4 & 3, 0, 0).flags(0, 0);
    b.ue(frameBits, orderType);
    if (orderType === 0) b.ue(orderBits);
    if (orderType === 1) b.flags(noDelta).ue(0, 0, 0);
    b.ue(references).flags(1).ue(width, height).flags(bits >> 12 & 1);
    if (!(bits >> 12 & 1)) b.flags(bits >> 1 & 1);
    b.flags(direct, 0, 1);
    b.flags(0, 0, 0, 0, 0, 0, 0, 0, 1);            // of all that could be said about showing it, only this:
    b.flags(1).ue(0, 0, 16, 16, this.held, kept);  // how many are held back, and kept
    return b.unit(0x67);
  }
  static picture(p, set) {
    const [, , , bits, , , , , , cabac, orderPresent, deblocking, redundant, qp, qs, chroma, chroma2, list0, list1] = p;
    const eight = bits >> 13 & 1, lists = new Uint8Array(p.buffer, p.byteOffset + 80, 224);
    const b = new Bits().ue(set, 0).flags(cabac, orderPresent).ue(0, list0, list1).flags(bits >> 8 & 1).put(bits >> 9 & 3, 2);
    b.se(qp).se(qs).se(chroma).flags(deblocking, bits >> 7 & 1, redundant).flags(eight);
    const plain = lists.every(v => v === 16);
    b.flags(!plain);
    for (let i = 0; !plain && i < (eight ? 8 : 6); ++i) {
      const at = i < 6 ? i * 16 : 96 + (i - 6) * 64, size = i < 6 ? 16 : 64;
      b.flags(1);
      for (let k = 0, last = 8; k < size; last = lists[at + k++]) b.se((lists[at + k] - last) << 24 >> 24);
    }
    return b.se(chroma2).unit(0x68);
  }
}

// AV1. Direct3D's drivers get what the headers say, and the browser wants headers, so here are new ones. Every frame is shown at
// once: a program says of none that is kept for later when its time has come, it just uses the texture. In which of the eight
// places a frame is kept is only seen from what the next one finds there, so each waits for the next, unless somebody wants to
// see it before: then it goes without being kept, and once more later.
class AV1 {
  constructor(output, error, wanted) {
    this.wanted = wanted;
    this.places = Array(8).fill(null);  // what the browser's decoder has there
    this.decoder = new VideoDecoder({output, error});
    this.decoder.configure({codec: VIDEO[2], optimizeForLatency: true});
  }
  get state() { return this.decoder.state; }
  decode(stamp, params, data) {
    const now = AV1.read(params, data);
    if (this.next) {
      const last = this.next;
      this.next = null;
      this.give(last, now.map.reduce((kept, of, i) => kept | (of === last.texture) << i, 0));
    } else if (now.type && !this.places.some(p => p)) {
      throw new Error('it begins in the middle');
    }
    now.stamp = stamp;
    if (now.type === 0 && now.shown) this.give(now, 255);
    else this.next = now;
  }
  give(f, kept) {
    // A key frame that is not shown is kept in some places only, which cannot be said of one that is.
    const type = f.type === 0 ? kept === 255 || !this.places.some(p => p) ? 0 : 2 : f.type === 2 ? 2 : 1;
    const data = AV1.unit(f, type, kept, this.places);
    if (!f.given || kept) this.decoder.decode(new EncodedVideoChunk({type: type ? 'delta' : 'key', timestamp: f.stamp, data}));
    f.given = true;
    for (let i = 0; i < 8; ++i) if (kept >> i & 1) this.places[i] = {texture: f.texture, hint: f.hint, motion: f.motion};
  }
  hurry() { if (this.next && !this.next.given && this.wanted(this.next.stamp)) this.give(this.next, 0); }
  flush() {
    this.hurry();
    return this.decoder.flush();
  }
  close() { this.decoder.close(); }

  static still = [0, 0, 65536, 0, 0, 65536];  // no motion
  static read(params, data) {  // DXVA_PicParams_AV1, the number of tiles and the size of each
    const v = new DataView(params.buffer, params.byteOffset, params.byteLength), u8 = i => v.getUint8(i), i8 = i => v.getInt8(i), u16 = i => v.getUint16(i, true), u32 = i => v.getUint32(i, true);
    const list = (n, f) => Array.from({length: n}, (_, i) => f(i)), tools = u32(280), tool = i => tools >> i & 1, format = u8(284), loop = u8(553), segments = u8(606), grain = u16(746);
    const tiles = list(u32(912), i => u32(916 + i * 4));
    const refs = list(7, i => 288 + i * 36);
    const f = {
      width: u32(0), height: u32(4), most: [u32(8), u32(12)], texture: u8(16), depth: u8(18), profile: u8(19), columns: list(u8(20), i => u16(24 + i * 2)), rows: list(u8(21), i => u16(152 + i * 2)), context: u16(22),
      large: tool(0), intraEdge: tool(1), interintra: tool(2), masked: tool(3), warped: tool(4), dual: tool(5), joint: tool(6), screen: tool(7), whole: tool(8), cdefs: tool(9), restores: tool(10), grainy: tool(11),
      blockCopy: tool(12), precise: tool(13), switchable: tool(14), filterIntra: tool(15), noEndUpdate: tool(16), noUpdate: tool(17), compound: tool(18), skips: tool(19), reduced: tool(20), scaled: tool(21),
      transform: tools >> 22 & 3, usesMotion: tool(24), hasMotion: tool(25),
      type: format & 3, shown: format >> 2 & 1, mono: format >> 6 & 1, primary: u8(285), hint: u8(286), hintBits: u8(287),
      refs: refs.map(at => u8(at + 33)), motion: refs.map(at => { const type = u8(at + 32) >> 1 & 3; return {type, params: type ? list(6, k => v.getInt32(at + 8 + k * 4, true)) : AV1.still}; }),
      map: list(8, i => u8(540 + i)),
      levels: list(4, i => u8(548 + i)), sharpness: u8(552), loopDeltas: loop & 1, blockLoop: loop >> 3 & 1, blockLoops: loop >> 2 & 1, deltas: list(10, i => i8(554 + i)), blockLoopScale: u8(564),
      restore: list(3, i => u8(565 + i)), unit: list(3, i => u16(568 + i * 2)),
      blockQ: u8(576) & 1, blockQScale: u8(576) >> 1 & 3, q: u8(577), qDeltas: list(5, i => i8(578 + i)), matrices: list(3, i => u8(583 + i)),  // y dc, u dc, v dc, u ac, v ac
      damping: u8(588) & 3, cdefBits: u8(588) >> 2 & 3, cdef: list(8, i => [u8(589 + i), u8(597 + i)]), filter: u8(605),
      segmented: segments & 1, newMap: segments >> 1 & 1, mapInTime: segments >> 3 & 1, features: list(8, i => u8(610 + i)), values: list(8, i => list(8, k => v.getInt16(618 + i * 16 + k * 2, true))),
      grain: {on: grain & 1, scaling: grain >> 1 & 3, fromLuma: grain >> 3 & 1, lag: grain >> 4 & 3, shift: grain >> 6 & 3, scale: grain >> 8 & 3, overlap: grain >> 10 & 1, clip: grain >> 11 & 1, seed: u16(748),
        points: [[750, 778], [779, 799], [800, 820]].map(([at, n]) => list(u8(n), i => [u8(at + i * 2), u8(at + i * 2 + 1)])), factors: [821, 845, 870].map(at => list(25, i => u8(at + i))),
        mix: [[u8(895), u8(896), u16(900)], [u8(897), u8(898), u16(902)]]},
      tiles, data,
    };
    if (f.scaled) throw new Error('AV1 in other widths than it is shown');
    if (tiles.length !== f.columns.length * f.rows.length || tiles.reduce((a, b) => a + b, 0) !== data.length) throw new Error('AV1 with tiles missing');
    return f;
  }

  static signed(b, v, bits) { b.put(v & (1 << bits) - 1, bits); }
  static below(b, v, n) {  // a number less than n
    const w = 32 - Math.clz32(n), m = (1 << w) - n;
    if (v < m) b.put(v, w - 1);
    else b.put(v + m >> 1, w - 1).put(v + m & 1, 1);
  }
  static block(b, kind, more = []) {  // a header with its size, and what follows it
    while (b.count & 7) b.put(0, 1);
    const size = b.bytes.length + more.reduce((sum, m) => sum + m.length, 0), out = [kind << 3 | 2];
    for (let n = size; ; n >>= 7) if (n > 127) out.push(n & 127 | 128); else { out.push(n); break; }
    return [Uint8Array.from(out), Uint8Array.from(b.bytes), ...more];
  }
  static sequence(f) {
    const b = new Bits().put(f.profile, 3).flags(0, 0, 0, 0).put(0, 5).put(0, 12).put(13, 5).put(0, 1);
    const [w, h] = f.most.map(n => 32 - Math.clz32(n - 1 || 1));
    b.put(w - 1, 4).put(h - 1, 4).put(f.most[0] - 1, w).put(f.most[1] - 1, h);
    b.flags(0, f.large, f.filterIntra, f.intraEdge, f.interintra, f.masked, 1, f.dual, f.hintBits);
    if (f.hintBits) b.flags(f.joint, f.hasMotion);
    b.flags(1, 1);
    if (f.hintBits) b.put(f.hintBits - 1, 3);
    b.flags(0, f.cdefs, f.restores, f.depth > 8);
    if (f.profile !== 1) b.flags(f.mono);
    b.flags(0, 0);  // its colors are the program's business
    if (!f.mono) b.put(0, 2).flags(1);
    return AV1.block(b.flags(f.grainy, 1), 1);
  }
  static unit(f, type, kept, places) {
    const b = new Bits(), intra = type !== 1, log = n => n > 1 ? 32 - Math.clz32(n - 1) : 0;  // so many bits have n values
    const later = (x, y) => { const m = 1 << f.hintBits - 1, d = x - y; return f.hintBits ? (d & m - 1) - (d & m) : 0; };
    // The place of each frame it is made from, here. That may be another than in the video.
    const refs = intra ? [] : f.refs.map(i => {
      const of = f.map[i], at = places[i]?.texture === of ? i : places.findIndex(p => p?.texture === of);
      if (at < 0 || of === undefined) throw new Error('AV1 without a frame that it needs');
      return at;
    });
    const resized = f.width !== f.most[0] || f.height !== f.most[1];
    b.flags(0).put(type, 2).flags(1);
    if (type) b.flags(0);
    b.flags(f.noUpdate, f.screen);
    if (f.screen) b.flags(f.whole);
    b.flags(resized).put(f.hint, f.hintBits);
    const primary = intra ? 7 : f.primary;
    if (type === 1) b.put(primary, 3);
    if (type) b.put(kept, 8);
    if (!intra) {
      if (f.hintBits) b.flags(0);
      for (const r of refs) b.put(r, 3);
      if (resized) b.put(0, 7);
    }
    if (resized) for (const i of [0, 1]) b.put([f.width, f.height][i] - 1, 32 - Math.clz32(f.most[i] - 1 || 1));
    b.flags(0);
    if (intra) {
      if (f.screen) b.flags(f.blockCopy);
    } else {
      if (!(f.screen && f.whole)) b.flags(f.precise);
      b.flags(f.filter === 4);
      if (f.filter !== 4) b.put(f.filter, 2);
      b.flags(f.switchable);
      if (f.hintBits && f.hasMotion) b.flags(f.usesMotion);
    }
    if (!f.noUpdate) b.flags(f.noEndUpdate);

    // Tiles.
    const size = f.large ? 5 : 4, [columns, rows] = [f.width, f.height].map(n => 2 * (n + 7 >> 3) + (1 << size) - 1 >> size), widest = f.large ? 32 : 64, area = 4096 * 2304 >> 2 * (size + 2);
    const doubling = (block, target) => { let k = 0; while (block << k < target) ++k; return k; };
    const least = Math.max(doubling(area, rows * columns), doubling(widest, columns));
    b.flags(0);
    let at = 0;
    for (const w of f.columns) AV1.below(b, w - 1, Math.min(columns - at, widest)), at += w;
    const tallest = Math.max(1, Math.floor((least ? rows * columns >> least + 1 : rows * columns) / Math.max(...f.columns)));
    at = 0;
    for (const h of f.rows) AV1.below(b, h - 1, Math.min(rows - at, tallest)), at += h;
    const many = log(f.columns.length) + log(f.rows.length);
    if (many) b.put(f.context, many).put(3, 2);

    // How coarse it is.
    const delta = v => { b.flags(v); if (v) AV1.signed(b, v, 7); };
    b.put(f.q, 8);
    const [y, u, v, u2, v2] = f.qDeltas;
    delta(y);
    if (!f.mono) {
      const both = u !== v || u2 !== v2;
      b.flags(both);
      delta(u), delta(u2);
      if (both) delta(v), delta(v2);
    }
    const matrices = f.matrices[0] !== 255;
    b.flags(matrices);
    if (matrices) for (const m of f.matrices) b.put(m, 4);
    b.flags(f.segmented);
    if (f.segmented) {
      if (primary !== 7) {
        b.flags(f.newMap);
        if (f.newMap) b.flags(f.mapInTime);
        b.flags(1);
      }
      for (let i = 0; i < 8; ++i) for (let k = 0; k < 8; ++k) {
        const has = f.features[i] >> k & 1, bits = [8, 6, 6, 6, 6, 3, 0, 0][k];
        b.flags(has);
        if (has && k < 5) AV1.signed(b, f.values[i][k], bits + 1);
        else if (has) b.put(f.values[i][k], bits);
      }
    }
    if (f.q) b.flags(f.blockQ);
    if (f.q && f.blockQ) {
      b.put(f.blockQScale, 2);
      if (!f.blockCopy) b.flags(f.blockLoop);
      if (!f.blockCopy && f.blockLoop) b.put(f.blockLoopScale, 2).flags(f.blockLoops);
    }
    const exact = !f.qDeltas.some(d => d) && f.values.every((s, i) => !Math.min(255, Math.max(0, f.q + (f.segmented && f.features[i] & 1 ? s[0] : 0))));

    // What smooths it.
    if (!exact && !f.blockCopy) {
      b.put(f.levels[0], 6).put(f.levels[1], 6);
      if (!f.mono && (f.levels[0] || f.levels[1])) b.put(f.levels[2], 6).put(f.levels[3], 6);
      b.put(f.sharpness, 3).flags(f.loopDeltas);
      if (f.loopDeltas) {
        b.flags(1);
        for (const d of f.deltas) b.flags(1), AV1.signed(b, d, 7);
      }
      if (f.cdefs) {
        b.put(f.damping, 2).put(f.cdefBits, 2);
        for (let i = 0; i < 1 << f.cdefBits; ++i) for (const s of f.mono ? [f.cdef[i][0]] : f.cdef[i]) b.put(s & 63, 4).put(s >> 6, 2);
      }
      if (f.restores) {
        const planes = f.mono ? 1 : 3, used = f.restore.slice(0, planes);
        for (const r of used) b.put([0, 2, 3, 1][r], 2);
        if (used.some(r => r)) {
          // The size of a plane that has none may not be said.
          const luma = used[0] ? f.unit[0] : Math.max(6, ...[1, 2].filter(i => used[i]).map(i => f.unit[i]));
          if (f.large) b.flags(luma > 7);
          else b.flags(luma > 6), luma > 6 && b.flags(luma > 7);
          const color = [1, 2].find(i => used[i]);
          if (color) b.flags(f.unit[color] < (f.large ? Math.max(7, luma) : luma));
        }
      }
    }
    if (!exact) b.flags(f.transform === 2);

    // What it is made from.
    if (!intra) {
      b.flags(f.compound);
      if (f.compound && f.hintBits) {
        const hints = refs.map(r => places[r].hint), before = hints.filter(h => later(h, f.hint) < 0), after = hints.some(h => later(h, f.hint) > 0);
        const last = before.reduce((a, h) => a === null || later(h, a) > 0 ? h : a, null);
        if (last !== null && (after || before.some(h => later(h, last) < 0))) b.flags(f.skips);
      }
      b.flags(f.warped);
    }
    b.flags(f.reduced);
    const past = primary === 7 ? null : places[refs[primary]].motion;
    if (!intra) f.motion.forEach((m, i) => {
      b.flags(m.type);
      if (!m.type) return;
      b.flags(m.type === 2);
      if (m.type !== 2) b.flags(m.type === 1);
      const say = k => {
        const coarse = m.type === 1 && !f.precise, [reach, precision] = k > 1 ? [12, 15] : m.type === 1 ? [coarse ? 8 : 9, coarse ? 2 : 3] : [12, 6];
        const less = 16 - precision, one = k === 2 || k === 5 ? 65536 : 0, most = 1 << reach;
        const from = ((past ? past[i].params[k] : AV1.still[k]) >> less) - (one >> less), to = m.params[k] - one >> less;
        AV1.near(b, to + most, 2 * most + 1, from + most);
      };
      if (m.type >= 2) say(2), say(3);
      if (m.type === 3) say(4), say(5);
      say(0), say(1);
    });

    if (f.grainy) {
      const g = f.grain, [luma, ...colors] = g.points, points = p => { b.put(p.length, 4); for (const [x, y] of p) b.put(x, 8).put(y, 8); };
      b.flags(g.on);
      if (g.on) {
        b.put(g.seed, 16);
        if (type === 1) b.flags(1);
        points(luma);
        if (!f.mono) b.flags(g.fromLuma);
        const none = f.mono || g.fromLuma || !luma.length;
        if (!none) colors.forEach(points);
        const count = 2 * g.lag * (g.lag + 1), some = colors.map(c => !none && c.length > 0);
        b.put(g.scaling, 2).put(g.lag, 2);
        if (luma.length) for (const c of g.factors[0].slice(0, count)) b.put(c, 8);
        for (const i of [0, 1]) if (g.fromLuma || some[i]) for (const c of g.factors[i + 1].slice(0, count + (luma.length > 0))) b.put(c, 8);
        b.put(g.shift, 2).put(g.scale, 2);
        for (const i of [0, 1]) if (some[i]) b.put(g.mix[i][0], 8).put(g.mix[i][1], 8).put(g.mix[i][2], 9);
        b.flags(g.overlap, g.clip);
      }
    }

    while (b.count & 7) b.put(0, 1);
    if (f.tiles.length > 1) b.put(0, 8);
    const more = [];
    at = 0;
    f.tiles.forEach((n, i) => {
      if (i < f.tiles.length - 1) more.push(new Uint8Array([n - 1, n - 1 >> 8, n - 1 >> 16, n - 1 >> 24]));
      more.push(f.data.subarray(at, at += n));
    });
    const all = [...type ? [] : AV1.sequence(f), ...AV1.block(b, 6, more)], out = new Uint8Array(all.reduce((sum, p) => sum + p.length, 0));
    at = 0;
    for (const p of all) out.set(p, at), at += p.length;
    return out;
  }
  // v, which is less than n and probably near r.
  static near(b, v, n, r) {
    const recenter = (r, x) => x > 2 * r ? x : x >= r ? 2 * (x - r) : 2 * (r - x) - 1;
    let x = 2 * r <= n ? recenter(r, v) : recenter(n - 1 - r, n - 1 - v), less = 0;
    for (let i = 0; ; ++i) {
      const bits = i ? i + 2 : 3, a = 1 << bits;
      if (n <= less + 3 * a) return AV1.below(b, x - less, n - less);
      b.flags(x >= less + a);
      if (x < less + a) return void b.put(x - less, bits);
      less += a;
    }
  }
}

const frame = self.requestAnimationFrame?.bind(self) ?? (f => setTimeout(f, 16));

class Gpu {
  constructor(device, send) {
    this.device = device;
    this.send = send;
    this.made = new Map();        // what pntgpu has a number for
    this.helpers = new Map();     // pipelines of our own
    this.spare = new Map();       // buffers to read from, by size
    this.passing = [];            // buffers for this submission only
    this.reads = [];
    this.last = Promise.resolve();
    this.failures = 0;
    this.encoder = this.pass = null;
    this.kept = new Map();        // what was presented of each image, by its number: {texture, of, serial}, the oldest first
    this.serial = 0;              // of the last of those
    this.surfaces = new Map();    // what the kernel puts together from them
    this.shown = new Map();       // the page's canvases with a part of a surface
    this.asked = [];              // of the page, until the pictures have come that it speaks of
    this.messages = [];           // {message, at}: from where on they are still to be carried out
    this.decoders = new Map();
    this.pictures = new Map();    // decoded, by their stamps: {planes}, or null while they are awaited
    this.late = new Map();        // textures whose picture is still awaited: {stamp, color, width, height}, by the first plane's number and the layer
    this.parts = new Map();       // of views and bind groups: which textures, and layers from where to where
    device.addEventListener('uncapturederror', e => { if (this.failures++ < 50) this.tell(e.error.message); });
  }

  static async open(send, number, packed, ways) {
    const adapter = await navigator.gpu?.requestAdapter({powerPreference: 'high-performance'});
    if (!adapter) throw new Error('no WebGPU');
    const requiredLimits = {};
    for (const l of LIMITS) if (adapter.limits[l] !== undefined) requiredLimits[l] = adapter.limits[l];
    const device = await adapter.requestDevice({requiredFeatures: WANTED.filter(f => adapter.features.has(f)), requiredLimits});
    const gpu = new Gpu(device, send);
    const features = [...device.features];
    gpu.notes = [];
    // Decoders of phones may not answer at all: without them, programs have the GPU nevertheless.
    gpu.ways = ways ?? await Promise.all(VIDEO.map((_, codec) => Promise.race([gpu.way(codec), new Promise(r => setTimeout(r, 4000))])));
    ['vp9', 'h264', 'av1'].forEach((name, codec) => gpu.ways[codec] && features.push(`decodes-${name}`));
    if (device.features.has('texture-formats-tier1') && await gpu.filters('r16unorm')) features.push('norm16-filterable');
    send('webgpu\n' + features.join('\n') + (packed ? '\npacked' : '') + `\nnumber ${number}\n` + LIMITS.map(l => `${l} ${device.limits[l]}`).join('\n') + '\n');
    for (const n of gpu.notes) gpu.tell(n);
    return gpu;
  }

  // How pictures of this kind of video come from the decoder to the textures: 'planes' as they were decoded, or 'drawn' by the GPU,
  // which is all that phones allow with those of their video chips. Nothing if neither works: then the server decodes.
  async way(codec) {
    try {
      if (!(await VideoDecoder.isConfigSupported({codec: VIDEO[codec]})).supported) return;  // only on a secure page
    } catch {
      return;
    }
    let decoder, timer;
    try {
      const frame = await new Promise((output, error) => {
        timer = setTimeout(() => error(new Error('no picture')), 3000);
        decoder = new VideoDecoder({output, error});
        decoder.configure({codec: VIDEO[codec], optimizeForLatency: true});
        decoder.decode(new EncodedVideoChunk({type: 'key', timestamp: 0, data: Uint8Array.from(atob(SAMPLES[codec]), c => c.charCodeAt(0))}));
        decoder.flush().catch(error);
      });
      const said = [];
      try {
        for (const way of ['planes', 'drawn']) try {
          const seen = await this.sample(await this.planes(frame, way));
          if (seen.every((side, i) => side.every((v, k) => Math.abs(v - SAMPLE[i][k]) < 25))) return way;
          said.push(`${way}: ${seen.join(' | ')}`);
        } catch (e) {
          said.push(`${way}: ${e.message}`);
        }
      } finally {
        frame.close();
      }
      this.notes.push(`video: ${VIDEO[codec]} is left to the server; ${said.join('; ')}`);
    } catch (e) {
      this.notes.push(`video: ${VIDEO[codec]} is left to the server; ${e.message}`);
    } finally {
      clearTimeout(timer);
      if (decoder && decoder.state !== 'closed') decoder.close();
    }
  }
  // What is in the textures then, on the left and on the right.
  async sample(p) {
    const d = this.device, usage = GPUTextureUsage.COPY_SRC | GPUTextureUsage.COPY_DST;
    const to = ['r8unorm', 'rg8unorm'].map((format, i) => d.createTexture({size: [1280 >> i, 720 >> i], format, usage}));
    const buffer = d.createBuffer({size: 1024, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ});
    this.store(p, to, 0, 1280, 720);
    const e = d.createCommandEncoder();
    for (let i = 0; i < 4; ++i) e.copyTextureToBuffer({texture: to[i & 1], origin: [(i < 2 ? 300 : 900) >> (i & 1), 300 >> (i & 1)]}, {buffer, offset: i * 256, bytesPerRow: 256}, [1, 1]);
    d.queue.submit([e.finish()]);
    await buffer.mapAsync(GPUMapMode.READ);
    const b = new Uint8Array(buffer.getMappedRange().slice(0));
    for (const o of [buffer, ...to]) o.destroy();
    return [0, 512].map(at => [b[at], b[at + 256], b[at + 257]]);
  }

  async filters(format) {
    const d = this.device;
    d.pushErrorScope('validation');
    const layout = d.createBindGroupLayout({entries: [{binding: 0, visibility: GPUShaderStage.FRAGMENT, texture: {sampleType: 'float'}}]});
    d.createBindGroup({layout, entries: [{binding: 0, resource: d.createTexture({size: [1, 1], format, usage: GPUTextureUsage.TEXTURE_BINDING}).createView()}]});
    return !await d.popErrorScope();
  }

  answer(what, number, bytes = new Uint8Array()) {
    const m = new Uint8Array(8 + bytes.byteLength);
    new Uint32Array(m.buffer, 0, 2).set([what, number]);
    m.set(bytes, 8);
    this.send(m);
  }
  tell(text) { this.answer(4, 0, new TextEncoder().encode(text)); }

  get commands() { return this.encoder ??= this.device.createCommandEncoder(); }
  temporary(size, usage, mapped = false) {
    const b = this.device.createBuffer({size: Math.max(4, size + 3 & ~3), usage, mappedAtCreation: mapped});
    this.passing.push(b);
    return b;
  }

  // ---- what there is ----

  make(j) {
    const d = this.device, get = id => this.made.get(id);
    switch (j.k) {
      case 'buffer': this.made.set(j.id, d.createBuffer({size: Math.max(4, j.size), usage: j.usage})); break;
      case 'texture': this.made.set(j.id, d.createTexture(j.d)); break;
      case 'view':
        this.made.set(j.id, get(j.of).createView(j.d));
        if (/^rg?8unorm$/.test(get(j.of).format)) this.parts.set(j.id, [[j.of, j.d.baseArrayLayer ?? 0, (j.d.baseArrayLayer ?? 0) + (j.d.arrayLayerCount ?? 1)]]);
        break;
      case 'sampler': this.made.set(j.id, d.createSampler(j.d)); break;
      case 'shader': this.made.set(j.id, d.createShaderModule({code: j.code})); break;
      case 'layout': this.made.set(j.id, d.createBindGroupLayout(j.d)); break;
      case 'plan': this.made.set(j.id, d.createPipelineLayout({bindGroupLayouts: j.groups.map(g => g ? get(g) : this.nothing)})); break;
      case 'render':
        j.d.layout = get(j.plan);
        j.d.vertex.module = get(j.vs);
        j.d.fragment.module = j.ps ? get(j.ps) : this.shader('@fragment fn main() {}');
        this.made.set(j.id, d.createRenderPipeline(j.d));
        break;
      case 'compute': this.made.set(j.id, d.createComputePipeline({layout: get(j.plan), compute: {module: get(j.cs)}})); break;
      case 'resolve': this.resolve(j); break;
      case 'mips': this.mips(j); break;
      case 'clear': this.clear(j); break;
      case 'rects': this.rects(j); break;
      case 'video': this.convert(j); break;
    }
  }
  helper(key, f) {
    let p = this.helpers.get(key);
    if (!p) this.helpers.set(key, p = f());
    return p;
  }
  shader(code) { return this.helper(code, () => this.device.createShaderModule({code})); }
  get nothing() { return this.helper('nothing', () => this.device.createBindGroupLayout({entries: []})); }

  // ---- what WebGPU has no command for ----

  resolve(j) {
    const from = this.made.get(j.from), to = this.made.get(j.to);
    this.commands.beginRenderPass({colorAttachments: [{
      view: from.createView({format: j.format, dimension: '2d', baseMipLevel: j.mip, mipLevelCount: 1, baseArrayLayer: j.layer, arrayLayerCount: 1, usage: 16}),
      resolveTarget: to.createView({format: j.format, dimension: '2d', baseMipLevel: j.to_mip, mipLevelCount: 1, baseArrayLayer: j.to_layer, arrayLayerCount: 1, usage: 16}),
      loadOp: 'load', storeOp: 'store'}]}).end();
  }

  target(texture, mip, layer, volume, format) {
    const view = texture.createView({format, dimension: volume ? '3d' : '2d', baseMipLevel: mip, mipLevelCount: 1, baseArrayLayer: volume ? 0 : layer, arrayLayerCount: 1, usage: 16});
    return volume ? {view, depthSlice: layer} : {view};
  }
  clear(j) {
    const texture = this.made.get(j.of);
    for (let i = 0; i < j.count; ++i)
      this.commands.beginRenderPass({colorAttachments: [{...this.target(texture, j.mip, j.first + i, j.volume), clearValue: j.color, loadOp: 'clear', storeOp: 'store'}]}).end();
  }

  static whole = `@vertex fn vertex(@builtin(vertex_index) i: u32) -> @builtin(position) vec4<f32> {
    return vec4<f32>(f32(i & 1u) * 4.0 - 1.0, f32(i >> 1u) * 4.0 - 1.0, 0.0, 1.0);
}
`;
  mips(j) {
    const texture = this.made.get(j.of), d = this.device;
    const pipeline = this.helper(`mips ${j.format} ${j.volume}`, () => {
      const module = this.shader(Gpu.whole + `@group(0) @binding(0) var t: texture_${j.volume ? '3d' : '2d'}<f32>;
@group(0) @binding(1) var s: sampler;
@group(0) @binding(2) var<uniform> at: vec4<f32>;
@fragment fn fragment(@builtin(position) p: vec4<f32>) -> @location(0) vec4<f32> {
    return textureSampleLevel(t, s, ${j.volume ? 'vec3<f32>(p.xy * at.xy, at.z)' : 'p.xy * at.xy'}, 0.0);
}
`);
      return d.createRenderPipeline({layout: 'auto', vertex: {module}, fragment: {module, targets: [{format: j.format}]}});
    });
    const sampler = this.helper('linear', () => d.createSampler({minFilter: 'linear', magFilter: 'linear'}));
    for (let m = j.mip + 1; m < j.mip + j.mips; ++m) {
      const w = Math.max(1, texture.width >> m), h = Math.max(1, texture.height >> m), depth = Math.max(1, j.count >> m);
      for (let i = 0; i < (j.volume ? depth : j.count); ++i) {
        const at = this.temporary(16, GPUBufferUsage.UNIFORM, true);
        new Float32Array(at.getMappedRange()).set([1 / w, 1 / h, (i + 0.5) / depth, 0]);
        at.unmap();
        const source = texture.createView({format: j.format, dimension: j.volume ? '3d' : '2d', baseMipLevel: m - 1, mipLevelCount: 1, baseArrayLayer: j.volume ? 0 : j.first + i, arrayLayerCount: 1, usage: 4});
        const pass = this.commands.beginRenderPass({colorAttachments: [{...this.target(texture, m, j.volume ? i : j.first + i, j.volume, j.format), loadOp: 'load', storeOp: 'store'}]});
        pass.setPipeline(pipeline);
        pass.setBindGroup(0, d.createBindGroup({layout: pipeline.getBindGroupLayout(0), entries: [{binding: 0, resource: source}, {binding: 1, resource: sampler}, {binding: 2, resource: {buffer: at}}]}));
        pass.draw(3);
        pass.end();
      }
    }
  }

  rects(j) {
    const type = ['f32', 'u32', 'i32'][j.type], d = this.device;
    const pipeline = this.helper(`rects ${j.format} ${j.samples}`, () => {
      const module = this.shader(Gpu.whole + `@group(0) @binding(0) var<uniform> color: vec4<f32>;
@fragment fn fragment() -> @location(0) vec4<${type}> {
    return vec4<${type}>(color);
}
`);
      return d.createRenderPipeline({layout: 'auto', vertex: {module}, multisample: {count: j.samples}, fragment: {module, targets: [{format: j.format}]}});
    });
    const color = this.temporary(16, GPUBufferUsage.UNIFORM, true);
    new Float32Array(color.getMappedRange()).set(j.color);
    color.unmap();
    const pass = this.commands.beginRenderPass({colorAttachments: [{view: this.made.get(j.view), loadOp: 'load', storeOp: 'store'}]});
    pass.setPipeline(pipeline);
    pass.setBindGroup(0, d.createBindGroup({layout: pipeline.getBindGroupLayout(0), entries: [{binding: 0, resource: {buffer: color}}]}));
    for (const r of j.rects) pass.setScissorRect(...r), pass.draw(3);
    pass.end();
  }

  // ---- video ----
  // What is to be decoded goes to the decoder as soon as it arrives, and the lists go on without waiting for it. Only what uses
  // such a texture waits, and then what comes after it.

  feed(message) {
    const w = new Uint32Array(message);
    for (let at = 0; at < w.length; at += w[at + 1] >> 2) {
      if (w[at] === 32) this.end(w[at + 2]);
      if (w[at] !== 31) continue;
      const i = at + 2, [id, codec] = w.subarray(i, i + 2), stamp = w[i + 7], key = w[i + 8] & 1, again = w[i + 8] >> 1;
      this.pictures.set(stamp, null);
      try {
        let d = this.decoders.get(id);
        if (!d || d.state === 'closed') {
          const output = f => this.decoded(f, this.ways[codec]), error = e => this.undecoded(e.message);
          if (codec) {
            d = new (codec === 1 ? H264 : AV1)(output, error, stamp => this.pictures.get(stamp) === null);
          } else {
            if (!key) throw new Error('it begins in the middle');
            d = new VideoDecoder({output, error});
            d.configure({codec: VIDEO[codec], optimizeForLatency: true});
          }
          this.decoders.set(id, d);
        }
        const params = w[i + 10], data = new Uint8Array(message, i * 4 + 44 + params, w[i + 9]);
        if (codec) {
          d.decode(stamp, new Int32Array(message, i * 4 + 44, params >> 2), data);
          continue;
        }
        d.decode(new EncodedVideoChunk({type: key ? 'key' : 'delta', timestamp: stamp, data}));
        // "Show what is kept in this place."
        if (again) d.decode(new EncodedVideoChunk({type: 'delta', timestamp: stamp, data: new Uint8Array([0x88 | again - 1])}));
      } catch (e) {
        this.undecoded(e.message);
      }
    }
  }
  end(id) {
    const d = this.decoders.get(id);
    this.decoders.delete(id);
    // What is under way may still be shown.
    if (d && d.state !== 'closed') d.flush().catch(() => {}).then(() => { if (d.state !== 'closed') d.close(); });
  }
  undecoded(why) {
    if (this.failures++ < 50) this.tell(`video: ${why}`);
    for (const [stamp, p] of this.pictures) if (!p) this.pictures.delete(stamp);
    for (const [key, l] of this.late) if (!this.pictures.has(l.stamp)) this.late.delete(key);
    this.go();
  }
  async decoded(frame, way) {
    const stamp = frame.timestamp;
    if (this.pictures.get(stamp) !== null) return frame.close();  // it has come before, or nobody wants it any more
    try {
      const p = await this.planes(frame, way);
      if (this.pictures.has(stamp)) this.pictures.set(stamp, p);
      else p.free?.();
    } catch (e) {
      return this.undecoded(e.message);
    } finally {
      frame.close();
    }
    for (const [key, l] of this.late) if (l.stamp === stamp) this.fill(key, l);
    this.go();
  }
  forget(stamp) {
    this.pictures.get(stamp)?.free?.();
    this.pictures.delete(stamp);
  }
  async planes(frame, way) {
    const {width, height} = frame.visibleRect, w = width + 1 >> 1, h = height + 1 >> 1;
    if (way === 'drawn') return this.drawn(frame, width, height, w, h);
    // As it was decoded, so that nothing is lost on the way through RGB.
    const both = frame.format === 'NV12';
    if (!both && frame.format !== 'I420') throw new Error(`pictures come as ${frame.format}`);
    const layout = [{offset: 0, stride: width}, {offset: width * height, stride: both ? w * 2 : w}];
    if (!both) layout.push({offset: width * height + w * h, stride: w});
    const data = new Uint8Array(width * height + w * h * 2);
    await frame.copyTo(data, {layout});
    const color = both ? data.subarray(width * height) : new Uint8Array(w * h * 2);
    if (!both) for (let i = 0, u = width * height, v = u + w * h; i < w * h; ++i) color[i * 2] = data[u + i], color[i * 2 + 1] = data[v + i];
    return {width, height, data, color};
  }
  // The GPU can show the picture, but only as RGB. From that, what it was made of.
  drawn(frame, width, height, w, h) {
    const d = this.device, space = frame.colorSpace, bt601 = ['smpte170m', 'bt470bg'].includes(space?.matrix) || !space?.matrix && height < 720;
    const size = [frame.displayWidth, frame.displayHeight], usage = GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC;
    const rgb = d.createTexture({size, format: 'rgba8unorm', usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_DST | GPUTextureUsage.TEXTURE_BINDING});
    d.queue.copyExternalImageToTexture({source: frame}, {texture: rgb}, size);
    const parts = [d.createTexture({size: [width, height], format: 'r8unorm', usage}), d.createTexture({size: [w, h], format: 'rg8unorm', usage})];
    const e = d.createCommandEncoder(), sampler = this.helper('linear', () => d.createSampler({minFilter: 'linear', magFilter: 'linear'}));
    parts.forEach((texture, i) => {
      const pipeline = this.helper(`planes ${i} ${bt601} ${!!space?.fullRange}`, () => {
        const [r, b] = bt601 ? [.299, .114] : [.2126, .0722], [range, low, colors] = space?.fullRange ? [1, 0, 1] : [219 / 255, 16 / 255, 224 / 255];
        const module = this.shader(Gpu.whole + `@group(0) @binding(0) var rgb: texture_2d<f32>;
@group(0) @binding(1) var s: sampler;
@group(0) @binding(2) var<uniform> size: vec2<f32>;
@fragment fn fragment(@builtin(position) p: vec4<f32>) -> @location(0) vec4<f32> {
    let c = textureSampleLevel(rgb, s, p.xy / size, 0.0).rgb;
    let y = dot(c, vec3<f32>(${r}, ${1 - r - b}, ${b}));
    return ${i ? `vec4<f32>(vec2<f32>((c.b - y) / ${2 * (1 - b)}, (c.r - y) / ${2 * (1 - r)}) * ${colors} + 128.0 / 255.0, 0.0, 1.0)` : `vec4<f32>(y * ${range} + ${low}, 0.0, 0.0, 1.0)`};
}
`);
        return d.createRenderPipeline({layout: 'auto', vertex: {module}, fragment: {module, targets: [{format: texture.format}]}});
      });
      const buffer = d.createBuffer({size: 8, usage: GPUBufferUsage.UNIFORM, mappedAtCreation: true});
      new Float32Array(buffer.getMappedRange()).set([texture.width, texture.height]);
      buffer.unmap();
      const pass = e.beginRenderPass({colorAttachments: [{view: texture.createView(), loadOp: 'clear', storeOp: 'store'}]});
      pass.setPipeline(pipeline);
      pass.setBindGroup(0, d.createBindGroup({layout: pipeline.getBindGroupLayout(0), entries: [rgb.createView(), sampler, {buffer}].map((resource, binding) => ({binding, resource}))}));
      pass.draw(3);
      pass.end();
    });
    d.queue.submit([e.finish()]);
    rgb.destroy();
    return {width, height, parts, free: () => parts.forEach(t => t.destroy())};
  }
  // From here on the texture is to have this picture.
  expect([, , y, color, layer, width, height, stamp]) {
    if (this.encoder) this.device.queue.submit([this.encoder.finish()]), this.encoder = null;  // that still means what was there before
    const key = y * 4096 + layer, before = this.late.get(key);
    if (before) this.forget(before.stamp);  // nobody wanted to see it
    this.late.delete(key);
    if (!this.pictures.has(stamp)) return;
    const l = {stamp, y, color, layer, width, height};
    if (this.pictures.get(stamp)) this.fill(key, l);
    else this.late.set(key, l);
  }
  fill(key, {stamp, y, color, layer, width, height}) {
    const p = this.pictures.get(stamp), to = [this.made.get(y), this.made.get(color)];
    this.pictures.delete(stamp);
    this.late.delete(key);
    if (!to[0] || !to[1]) return p.free?.();
    this.store(p, to, layer, width, height);
  }
  store(p, to, layer, width, height) {
    width = Math.min(width, p.width), height = Math.min(height, p.height);
    const sizes = [[width, height], [Math.min(width + 1 >> 1, to[1].width), Math.min(height + 1 >> 1, to[1].height)]], origin = [0, 0, layer];
    if (!p.parts) {
      this.device.queue.writeTexture({texture: to[0], origin}, p.data, {bytesPerRow: p.width}, sizes[0]);
      this.device.queue.writeTexture({texture: to[1], origin}, p.color, {bytesPerRow: (p.width + 1 >> 1) * 2}, sizes[1]);
      return;
    }
    const e = this.device.createCommandEncoder();
    p.parts.forEach((texture, i) => e.copyTextureToTexture({texture}, {texture: to[i], origin}, sizes[i]));
    this.device.queue.submit([e.finish()]);
    p.free();
  }
  awaited(parts) {
    for (const [of, from, to] of parts ?? [])
      for (const l of this.late.values()) if ((l.y === of || l.color === of) && l.layer >= from && l.layer < to) return true;
    return false;
  }

  convert(j) {
    const d = this.device, [y, color, to] = [j.y, j.color, j.to].map(id => this.made.get(id));
    const pipeline = this.helper(`video ${j.format}`, () => {
      const module = this.shader(Gpu.whole + `struct At { source: vec4<f32>, dest: vec4<f32>, size: vec2<f32>, bt601: f32, full: f32 }
@group(0) @binding(0) var y: texture_2d<f32>;
@group(0) @binding(1) var c: texture_2d<f32>;
@group(0) @binding(2) var s: sampler;
@group(0) @binding(3) var<uniform> at: At;
@fragment fn fragment(@builtin(position) p: vec4<f32>) -> @location(0) vec4<f32> {
    let t = (p.xy - at.dest.xy) / (at.dest.zw - at.dest.xy);
    let place = mix(at.source.xy, at.source.zw, t);
    // Not from beyond the part that is meant: what is there is no picture.
    var v = vec3<f32>(textureSampleLevel(y, s, clamp(place, at.source.xy + 0.5, at.source.zw - 0.5) / at.size, 0.0).r,
                      textureSampleLevel(c, s, clamp(place, at.source.xy + 1.0, at.source.zw - 1.0) / at.size, 0.0).rg) - vec3<f32>(0.0, 128.0, 128.0) / 255.0;
    if (at.full == 0.0) { v = vec3<f32>((v.x - 16.0 / 255.0) * 255.0 / 219.0, v.yz * 255.0 / 224.0); }
    let k = select(vec2<f32>(0.2126, 0.0722), vec2<f32>(0.299, 0.114), at.bt601 != 0.0);
    let r = v.x + 2.0 * (1.0 - k.x) * v.z;
    let b = v.x + 2.0 * (1.0 - k.y) * v.y;
    let g = (v.x - k.x * r - k.y * b) / (1.0 - k.x - k.y);
    let inside = all(t >= vec2<f32>(0.0)) && all(t < vec2<f32>(1.0));
    return vec4<f32>(select(vec3<f32>(0.0), saturate(vec3<f32>(r, g, b)), inside), 1.0);
}
`);
      return d.createRenderPipeline({layout: 'auto', vertex: {module}, fragment: {module, targets: [{format: j.format}]}});
    });
    const l = Math.max(0, j.area[0]), t = Math.max(0, j.area[1]), r = Math.min(to.width, j.area[2]), b = Math.min(to.height, j.area[3]);
    if (l >= r || t >= b) return;
    const at = this.temporary(48, GPUBufferUsage.UNIFORM, true);
    new Float32Array(at.getMappedRange()).set([...j.source, ...j.dest, y.width, y.height, j.bt601, j.full]);
    at.unmap();
    const one = x => x.createView({dimension: '2d', baseArrayLayer: j.layer, arrayLayerCount: 1});
    const sampler = this.helper('linear', () => d.createSampler({minFilter: 'linear', magFilter: 'linear'}));
    const pass = this.commands.beginRenderPass({colorAttachments: [{...this.target(to, 0, j.to_layer, false, j.format), loadOp: 'load', storeOp: 'store'}]});
    pass.setPipeline(pipeline);
    pass.setBindGroup(0, d.createBindGroup({layout: pipeline.getBindGroupLayout(0), entries: [one(y), one(color), sampler, {buffer: at}].map((resource, binding) => ({binding, resource}))}));
    pass.setScissorRect(l, t, r - l, b - t);
    pass.draw(3);
    pass.end();
  }

  // WebGPU copies whole words, and not within a buffer.
  copy(from, at, to, where, bytes) {
    const e = this.commands;
    if (!((at | where | bytes) & 3)) {
      if (from !== to) return e.copyBufferToBuffer(from, at, to, where, bytes);
      const between = this.temporary(bytes, GPUBufferUsage.COPY_SRC | GPUBufferUsage.COPY_DST);
      e.copyBufferToBuffer(from, at, between, 0, bytes);
      return e.copyBufferToBuffer(between, 0, to, where, bytes);
    }
    const from0 = at & ~3, to0 = where & ~3, some = (at + bytes + 3 & ~3) - from0, all = (where + bytes + 3 & ~3) - to0;
    const usage = GPUBufferUsage.COPY_SRC | GPUBufferUsage.COPY_DST | GPUBufferUsage.STORAGE;
    const a = this.temporary(some, usage), b = this.temporary(all, usage), k = this.temporary(16, GPUBufferUsage.UNIFORM, true);
    e.copyBufferToBuffer(from, from0, a, 0, some);
    e.copyBufferToBuffer(to, to0, b, 0, all);
    new Uint32Array(k.getMappedRange()).set([at - from0, where - to0, bytes, 0]);
    k.unmap();
    const pipeline = this.helper('bytes', () => this.device.createComputePipeline({layout: 'auto', compute: {module: this.shader(`
@group(0) @binding(0) var<storage, read> a: array<u32>;
@group(0) @binding(1) var<storage, read_write> b: array<u32>;
@group(0) @binding(2) var<uniform> k: vec4<u32>;
@compute @workgroup_size(64) fn main(@builtin(global_invocation_id) id: vec3<u32>) {
    let w = id.x + id.y * 65535u * 64u;
    if (w >= arrayLength(&b)) { return; }
    var v = b[w];
    for (var i = 0u; i < 4u; i++) {
        let at = w * 4u + i;
        if (at < k.y || at >= k.y + k.z) { continue; }
        let f = at - k.y + k.x;
        v = insertBits(v, a[f / 4u] >> ((f & 3u) * 8u), i * 8u, 8u);
    }
    b[w] = v;
}
`)}}));
    const pass = e.beginComputePass(), groups = Math.ceil(all / 256);
    pass.setPipeline(pipeline);
    pass.setBindGroup(0, this.device.createBindGroup({layout: pipeline.getBindGroupLayout(0), entries: [a, b, k].map((buffer, binding) => ({binding, resource: {buffer}}))}));
    pass.dispatchWorkgroups(Math.min(groups, 65535), Math.ceil(groups / 65535));
    pass.end();
    e.copyBufferToBuffer(b, 0, to, to0, all);
  }

  // ---- reading ----

  place(size) {  // to read `size` bytes from later
    size = size + 3 & ~3;
    return this.spare.get(size)?.pop() ?? this.device.createBuffer({size, usage: GPUBufferUsage.MAP_READ | GPUBufferUsage.COPY_DST});
  }
  async fetch({buffer, what, number, skip = 0, bytes}) {
    try {
      await buffer.mapAsync(GPUMapMode.READ);
      const data = new Uint8Array(buffer.getMappedRange()).slice(skip, skip + bytes);
      buffer.unmap();
      const list = this.spare.get(buffer.size) ?? [];
      if (list.length < 4) this.spare.set(buffer.size, list), list.push(buffer);
      else buffer.destroy();
      return () => this.answer(what, number, data);
    } catch (e) {
      return () => this.tell(`reading: ${e.message}`);
    }
  }

  submit(number, counts) {
    if (counts) {
      const between = this.temporary(counts * 8, GPUBufferUsage.QUERY_RESOLVE | GPUBufferUsage.COPY_SRC), buffer = this.place(counts * 8);
      this.commands.resolveQuerySet(this.queries, 0, counts, between, 0);
      this.commands.copyBufferToBuffer(between, 0, buffer, 0, counts * 8);
      this.reads.push({buffer, what: 3, number, bytes: counts * 8});
    }
    if (this.encoder) this.device.queue.submit([this.encoder.finish()]);
    this.encoder = null;
    this.look();
    for (const b of this.passing) b.destroy();
    this.passing = [];
    const all = this.reads.length ? Promise.all(this.reads.map(r => this.fetch(r))) : this.device.queue.onSubmittedWorkDone().then(() => []);
    this.reads = [];
    this.last = Promise.all([this.last, all]).then(([, answers]) => {
      for (const f of answers) f();
      this.answer(1, number);
    });
  }
  get queries() { return this.helper('queries', () => this.device.createQuerySet({type: 'occlusion', count: kQueries})); }

  begin(w, f, i) {
    const get = id => this.made.get(id), n = w[i], colors = [];
    for (let k = 0, p = i + 1; k < n; ++k, p += 7) {
      if (!w[p]) {
        colors.push(null);
        continue;
      }
      const c = {view: get(w[p]), loadOp: w[p + 2] ? 'clear' : 'load', storeOp: 'store'};
      if (w[p + 1] !== 0xFFFFFFFF) c.depthSlice = w[p + 1];
      if (w[p + 2]) c.clearValue = [f[p + 3], f[p + 4], f[p + 5], f[p + 6]];
      colors.push(c);
    }
    const p = i + 1 + n * 7, d = {colorAttachments: colors, occlusionQuerySet: this.queries}, flags = w[p + 1];
    if (w[p]) {
      const a = d.depthStencilAttachment = {view: get(w[p])};
      if (flags & 16) a.depthReadOnly = true;
      else if (flags & 1) a.depthLoadOp = flags & 4 ? 'clear' : 'load', a.depthStoreOp = 'store', a.depthClearValue = f[p + 2];
      if (flags & 32) a.stencilReadOnly = true;
      else if (flags & 2) a.stencilLoadOp = flags & 8 ? 'clear' : 'load', a.stencilStoreOp = 'store', a.stencilClearValue = w[p + 3];
    }
    this.pass = this.commands.beginRenderPass(d);
  }

  // ---- a submission ----

  take(message) {
    this.feed(message);
    this.messages.push({message, at: 0});
    this.go();
  }
  go() {
    clearTimeout(this.patience);
    for (const d of this.decoders.values()) clearTimeout(d.timer);
    while (this.messages.length) {
      if (this.unheard()) return;
      const m = this.messages[0];
      m.at = this.run(m.message, m.at);
      if (m.at < m.message.byteLength >> 2) {  // it needs a picture that is still being decoded
        this.patience = setTimeout(() => {  // which may never come
          this.late.clear();
          if (this.failures++ < 50) this.tell('video: a picture did not come');
          this.go();
        }, 2000);
        for (const d of this.decoders.values()) d.hurry?.();
        return;
      }
      this.messages.shift();
    }
  }

  run(message, at) {
    const w = new Uint32Array(message), f = new Float32Array(message), s = new Int32Array(message), bytes = new Uint8Array(message);
    const get = id => this.made.get(id), text = new TextDecoder();
    for (; at < w.length; at += w[at + 1] >> 2) try {
      const i = at + 2, end = at + (w[at + 1] >> 2), p = this.pass;
      switch (w[at]) {
        case 1: {
          const j = JSON.parse(text.decode(bytes.subarray(i * 4 + 4, i * 4 + 4 + w[i])));
          if (j.k === 'video' && this.awaited([[j.y, j.layer, j.layer + 1]])) return at;
          this.make(j);
          break;
        }
        case 2: this.device.queue.writeBuffer(get(w[i]), w[i + 1], message, i * 4 + 8, (end - i) * 4 - 8); break;
        case 3: {
          const entries = [], parts = [];
          for (let k = 0, e = i + 3; k < w[i + 2]; ++k, e += 5)
            parts.push(...this.parts.get(w[e + 2]) ?? []), entries.push({binding: w[e], resource: w[e + 1] ? get(w[e + 2]) : {buffer: get(w[e + 2]), offset: w[e + 3], size: w[e + 4]}});
          this.made.set(w[i], this.device.createBindGroup({layout: get(w[i + 1]), entries}));
          if (parts.length) this.parts.set(w[i], parts);
          break;
        }
        case 4: {
          const b = this.temporary(w[i + 2], w[i + 1], true);
          new Uint8Array(b.getMappedRange()).set(bytes.subarray(i * 4 + 12, i * 4 + 12 + w[i + 2]));
          b.unmap();
          this.made.set(w[i], b);
          this.short.push(w[i]);
          break;
        }
        case 5: this.begin(w, f, i); break;
        case 6: p.end(); this.pass = null; break;
        case 7: p.setPipeline(get(w[i])); break;
        case 8:
          if (this.late.size && this.awaited(this.parts.get(w[i + 1]))) return at;
          p.setBindGroup(w[i], get(w[i + 1]), w, i + 3, w[i + 2]);
          break;
        case 9: p.setVertexBuffer(w[i], get(w[i + 1]), w[i + 2]); break;
        case 10: p.setIndexBuffer(get(w[i]), w[i + 1] ? 'uint32' : 'uint16', w[i + 2]); break;
        case 11: p.setViewport(f[i], f[i + 1], f[i + 2], f[i + 3], f[i + 4], f[i + 5]); break;
        case 12: p.setScissorRect(w[i], w[i + 1], w[i + 2], w[i + 3]); break;
        case 13: p.setBlendConstant([f[i], f[i + 1], f[i + 2], f[i + 3]]); break;
        case 14: p.setStencilReference(w[i]); break;
        case 15: p.draw(w[i], w[i + 1], w[i + 2], w[i + 3]); break;
        case 16: p.drawIndexed(w[i], w[i + 1], w[i + 2], s[i + 3], w[i + 4]); break;
        case 17: w[i + 2] ? p.drawIndexedIndirect(get(w[i]), w[i + 1]) : p.drawIndirect(get(w[i]), w[i + 1]); break;
        case 18: this.pass = this.commands.beginComputePass(); break;
        case 19: p.dispatchWorkgroups(w[i], w[i + 1], w[i + 2]); break;
        case 20: p.dispatchWorkgroupsIndirect(get(w[i]), w[i + 1]); break;
        case 21: this.copy(get(w[i]), w[i + 1], get(w[i + 2]), w[i + 3], w[i + 4]); break;
        case 22: {
          if (this.late.size && this.awaited([[w[i], w[i + 4], w[i + 4] + w[i + 12]]])) return at;
          const from = {texture: get(w[i]), mipLevel: w[i + 1], origin: [w[i + 2], w[i + 3], w[i + 4]]};
          const to = {texture: get(w[i + 5]), mipLevel: w[i + 6], origin: [w[i + 7], w[i + 8], w[i + 9]]}, size = [w[i + 10], w[i + 11], w[i + 12]];
          if (!w[i + 13]) {
            this.commands.copyTextureToTexture(from, to, size);
          } else {  // formats of the same size, of which WebGPU does not know that, or a copy within one layer
            const between = {buffer: this.temporary(w[i + 13] * w[i + 14] * size[2], GPUBufferUsage.COPY_SRC | GPUBufferUsage.COPY_DST), bytesPerRow: w[i + 13], rowsPerImage: w[i + 14]};
            this.commands.copyTextureToBuffer(from, between, size);
            this.commands.copyBufferToTexture(between, to, size);
          }
          break;
        }
        case 23: {
          const buffer = this.temporary(w[i + 10], GPUBufferUsage.COPY_SRC, true);
          new Uint8Array(buffer.getMappedRange()).set(bytes.subarray(i * 4 + 44, i * 4 + 44 + w[i + 10]));
          buffer.unmap();
          this.commands.copyBufferToTexture({buffer, bytesPerRow: w[i + 8], rowsPerImage: w[i + 9]}, {texture: get(w[i]), mipLevel: w[i + 1], origin: [w[i + 2], w[i + 3], w[i + 4]]}, [w[i + 5], w[i + 6], w[i + 7]]);
          break;
        }
        case 24: {
          if (this.late.size && this.awaited([[w[i + 1], w[i + 5], w[i + 5] + w[i + 8]]])) return at;
          const size = w[i + 9] * w[i + 10] * w[i + 8], buffer = this.place(size);
          this.commands.copyTextureToBuffer({texture: get(w[i + 1]), mipLevel: w[i + 2], origin: [w[i + 3], w[i + 4], w[i + 5]], aspect: w[i + 11] ? 'depth-only' : 'all'},
            {buffer, bytesPerRow: w[i + 9], rowsPerImage: w[i + 10]}, [w[i + 6], w[i + 7], w[i + 8]]);
          this.reads.push({buffer, what: 2, number: w[i], bytes: size});
          break;
        }
        case 25: {
          const from = w[i + 2] & ~3, skip = w[i + 2] - from, size = skip + w[i + 3] + 3 & ~3, buffer = this.place(size);
          this.commands.copyBufferToBuffer(get(w[i + 1]), from, buffer, 0, size);
          this.reads.push({buffer, what: 2, number: w[i], skip, bytes: w[i + 3]});
          break;
        }
        case 26:
          this.submit(w[i], w[i + 1]);
          for (const id of this.short) this.made.delete(id);
          this.short = [];
          break;
        case 27: p.beginOcclusionQuery(w[i]); break;
        case 28: p.endOcclusionQuery(); break;
        case 29:
          for (let k = i; k < end; ++k) {
            const o = get(w[k]);
            if (o instanceof GPUTexture || o instanceof GPUBuffer) o.destroy();
            this.made.delete(w[k]);
            this.parts.delete(w[k]);
            for (const [picture, all] of this.kept) if (all.some(p => p.of === w[k])) setTimeout(() => {  // the page may still ask for it
              const [gone, others] = [true, false].map(is => all.filter(p => (p.of === w[k]) === is));
              for (const p of gone) p.texture.destroy();
              all.splice(0, all.length, ...others);
              if (!all.length && this.kept.get(picture) === all) this.kept.delete(picture);
            }, 5000);
          }
          break;
        case 30: this.keep(w.subarray(i, end)); break;
        case 31: this.expect(w.subarray(i, i + 8)); break;
      }
    } catch (e) {  // the rest may still be good, and the program waits for the end
      if (this.failures++ < 50) this.tell(`command ${w[at]}: ${e.message}`);
    }
    return at;
  }

  // ---- what is seen ----
  // Presented pictures stay here. The page tells which of them, and what parts, went to which surface (DirectComposition's, or
  // that of a window), and in which canvas a surface is to be seen.

  static most = 24;  // pictures of one image that wait for the page
  // All of them together may take this many bytes. A window of a phone's screen has 15 million, and a phone that has no more
  // memory takes the GPU away, from all programs at once.
  static room = /Android|Mobile/.test(navigator.userAgent) ? 256e6 : 1e9;
  full(all) {
    if (all.length >= Gpu.most) return true;
    let bytes = 0;
    for (const pictures of this.kept.values()) for (const {texture: t} of pictures) bytes += t.width * t.height * 4;
    return all.length > 2 && bytes > Gpu.room;
  }
  // Whether there are that many. Then the program has to wait too, which it does when it hears that nothing is done. Not for ever:
  // the page may never hear of them.
  unheard() {
    clearTimeout(this.deaf);
    this.deaf = 0;
    // Those that only wait for their time are shown before there are too many: each has only what is new in it.
    if (this.asked[0]?.due > -Infinity && [...this.kept.values()].some(all => all.length && !all[0].seen && this.full(all))) this.hurry();
    if (this.asked.length || performance.now() < this.goes || ![...this.kept.values()].some(all => all.length && !all[0].seen && this.full(all))) return false;
    this.deaf = setTimeout(() => {
      this.goes = performance.now() + 1000;
      this.go();
    }, 2000);
    return true;
  }
  keep([of, layer, width, height, picture, serial]) {
    const from = this.made.get(of), format = from.format.replace('-srgb', '');
    if (!this.kept.has(picture)) this.kept.set(picture, []);
    const all = this.kept.get(picture);
    // The page speaks of a picture later than it comes, by as much as its own connection is slower than this one. Programs draw
    // the next one over it and may leave empty what is not new in that, so each stays as it was until the page has spoken of it.
    const p = all.length && (all[0].seen || this.full(all)) ? all.shift() : {};
    while (all.length > 1 && all[1].seen) all.shift().texture.destroy();  // more than were needed at once lately
    if (p.of !== of || p.texture.width !== width || p.texture.height !== height || p.texture.format !== format) {
      p.texture?.destroy();
      p.texture = this.device.createTexture({size: [width, height], format, usage: GPUTextureUsage.COPY_SRC | GPUTextureUsage.COPY_DST});
    }
    all.push(Object.assign(p, {of, serial, seen: false}));
    this.commands.copyTextureToTexture({texture: from, origin: [0, 0, layer]}, {texture: p.texture}, [width, height]);
    this.serial = serial;
  }

  page(message) {
    if (message.touched || message.turn) this.hurry();
    if (message.touched) return;
    if (message.turn) return this.turn(message);
    if (message.tab && this.of_tab(message)) return;
    if (message.answered) {
      for (const s of this.shown.values()) s.panes?.current?.answered(message.answered - performance.timeOrigin, performance.now());
      return;
    }
    this.asked.push(message);
    this.look();
    if (this.deaf) this.go();
  }
  hurry() {  // somebody waits for an answer
    this.pace.touch(performance.now());
    for (const m of this.asked) if (m.due !== undefined) m.due = -Infinity;
    if (this.asked.length) this.look();
  }
  // begins: for the display's picture that begins now.
  look(begins = false) {  // not while commands are being gathered: only between submissions
    if (this.encoder) return;
    const changed = new Set(), now = performance.now(), dues = [];
    for (const m of this.asked) {
      if (m.serial > this.serial) break;
      // Other tabs have their pictures by a way of their own.
      dues.push(m.due ??= m.when !== undefined && !this.afar.size ? this.pace.came(m.when, now) : this.pace.due);
    }
    for (let n = Pace.ready(dues, now, begins); n > 0; --n) {
      const m = this.asked.shift();
      if (m.tab) this.show_afar(m);
      else if (m.kept) this.put(m), changed.add(m.surface);
      else if (m.gone) this.surfaces.get(m.gone)?.texture.destroy(), this.surfaces.delete(m.gone);
      else if (m.hide) this.forget_rows(this.shown.get(m.hide)), this.shown.delete(m.hide);
      else this.show(m), changed.add(m.surface);
    }
    if (changed.size) for (const s of this.shown.values()) if (changed.has(s.surface)) s.old = true;
    if ((changed.size || this.asked[0]?.due !== undefined) && !this.soon) this.soon = frame(() => this.refresh());
    if (this.encoder) this.device.queue.submit([this.encoder.finish()]);
    this.encoder = null;
  }
  // ---- the other tabs ----
  // They show windows of the same program (app.js), and get the pixels that are new in them. The next ones go only when a tab has
  // drawn the last ones, and none while nobody sees it. Chromium 159 loses a message now and then, most often while another tab
  // opens, and tells nobody: what is not answered is sent again.
  afar = new Map();     // by tab and name: as in shown, with `news`, the part of the surface that is to be sent
  unanswered = new Map();  // by tab and name: {tries, timer}, for what has been sent
  tabs = new Map();     // by tab: {channel, rests}
  of_tab({tab, bye, rests, seen, show, hide}) {
    if (bye) {
      this.tabs.get(tab)?.channel.close();
      this.tabs.delete(tab);
      for (const [name, a] of this.afar) if (a.tab === tab) this.afar.delete(name), this.answered(name);
      return true;
    }
    if (!this.tabs.has(tab)) {
      if (!show) return true;
      this.tabs.set(tab, {channel: new BroadcastChannel(`dockernt-gpu ${tab}`), rests: false});
    }
    if (rests !== undefined) this.tabs.get(tab).rests = rests;
    if (seen) this.answered(`${tab} ${seen}`);
    this.send_soon();
    return !show && !hide;
  }
  show_afar({tab, show, hide, surface, x, y, width, height, opaque}) {
    if (hide) return this.afar.delete(`${tab} ${hide}`), this.answered(`${tab} ${hide}`);
    if (!this.tabs.has(tab)) return;
    this.afar.set(`${tab} ${show}`, {tab, show, surface, x, y, width, height, opaque, news: [x, y, x + width, y + height]});
    this.send_soon();
  }
  answered(name) {
    clearTimeout(this.unanswered.get(name)?.timer);
    this.unanswered.delete(name);
  }
  await_answer(name, one) {
    one.timer = setTimeout(() => {
      const a = this.afar.get(name);
      if (this.unanswered.get(name) !== one || !a) return;
      if (++one.tries > 5) return this.of_tab({tab: a.tab, bye: true});  // it has gone without a word; else it asks anew (app.js)
      one.timer = 0;
      a.news = [a.x, a.y, a.x + a.width, a.y + a.height];
      this.send_soon();
    }, 1000 << one.tries);
  }
  changed(surface, [l, t, r, b]) {
    for (const a of this.afar.values()) if (a.surface === surface) {
      const [x, y, right, bottom] = [Math.max(l, a.x), Math.max(t, a.y), Math.min(r, a.x + a.width), Math.min(b, a.y + a.height)];
      if (x >= right || y >= bottom) continue;
      const n = a.news;
      a.news = n ? [Math.min(n[0], x), Math.min(n[1], y), Math.max(n[2], right), Math.max(n[3], bottom)] : [x, y, right, bottom];
      this.send_soon();
    }
  }
  send_soon() {  // not with the display's pictures: there are none in a tab that nobody sees
    this.sending ??= setTimeout(() => {
      this.sending = null;
      for (const [name, a] of this.afar) {
        const last = this.unanswered.get(name);
        if (a.news && (!last || last.timer === 0) && !this.tabs.get(a.tab).rests && this.surfaces.has(a.surface)) this.send_pixels(name, a);
      }
    });
  }
  async send_pixels(name, a) {
    const [l, t, r, b] = a.news, w = r - l, h = b - t, stride = Math.ceil(w / 64) * 64, d = this.device, {channel} = this.tabs.get(a.tab);
    const {show, surface, x, y, width, height} = a, one = this.unanswered.get(name) ?? {tries: 0};
    a.news = null;
    one.timer = null;  // it is being read
    this.unanswered.set(name, one);
    const pipeline = this.helper(`afar ${a.opaque}`, () => {
      const module = this.shader(Gpu.whole + `@group(0) @binding(0) var t: texture_2d<f32>;
@group(0) @binding(1) var<uniform> at: vec4<i32>;
@fragment fn fragment(@builtin(position) p: vec4<f32>) -> @location(0) vec4<f32> {
    let c = textureLoad(t, vec2<i32>(p.xy) + at.xy, 0);
    return ${a.opaque ? 'vec4(c.rgb, 1)' : 'vec4(c.rgb / max(c.a, 0.001), c.a)'};
}
`);
      return d.createRenderPipeline({layout: 'auto', vertex: {module}, fragment: {module, targets: [{format: 'rgba8unorm'}]}});
    });
    const e = d.createCommandEncoder(), at = d.createBuffer({size: 16, usage: GPUBufferUsage.UNIFORM, mappedAtCreation: true});
    new Int32Array(at.getMappedRange()).set([l, t]);
    at.unmap();
    const texture = d.createTexture({size: [w, h], format: 'rgba8unorm', usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC});
    const buffer = d.createBuffer({size: stride * 4 * h, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ});
    const pass = e.beginRenderPass({colorAttachments: [{view: texture.createView(), loadOp: 'clear', storeOp: 'store'}]});
    pass.setPipeline(pipeline);
    pass.setBindGroup(0, d.createBindGroup({layout: pipeline.getBindGroupLayout(0), entries: [{binding: 0, resource: this.surfaces.get(a.surface).texture.createView()}, {binding: 1, resource: {buffer: at}}]}));
    pass.draw(3);
    pass.end();
    e.copyTextureToBuffer({texture}, {buffer, bytesPerRow: stride * 4}, [w, h]);
    d.queue.submit([e.finish()]);
    try {
      await buffer.mapAsync(GPUMapMode.READ);
      channel.postMessage({gpu: this.number, show, surface, width, height, x: l - x, y: t - y, w, h, stride, pixels: buffer.getMappedRange().slice()});
    } catch (e) {  // the tab, or the device, has gone meanwhile
      if (this.tabs.has(a.tab)) this.tell(`for another tab: ${e.message}`);
    } finally {
      for (const o of [buffer, texture, at]) o.destroy();
      if (this.unanswered.get(name) === one) this.await_answer(name, one);
    }
  }

  // Once for each of the display's pictures: what came in between nobody would have seen.
  refresh() {
    if (this.asked.length) this.look(true);
    this.soon = 0;
    const e = this.device.createCommandEncoder(), now = performance.now(), looks = [];
    let rolls = false, painted = false;
    for (const s of this.shown.values()) {
      const pane = s.panes?.current, busy = this.surfaces.has(s.surface) && pane?.busy(now);
      if (busy) rolls = true;
      else if (s.still) this.forget_rows(s), s.old = true;
      if (busy && !s.looking && (s.old || !s.rows)) looks.push([s, this.look_at_rows(e, s)]), s.old = false;
      else if (busy && s.still && !s.looking) painted = true, this.paint(e, s, pane.step(now));
      else if (s.old && !busy) s.old = false, painted = true, this.paint(e, s);
    }
    this.device.queue.submit([e.finish()]);
    if (painted) self.postMessage('shown'), this.times.push(now), this.times.length > 1000 && this.times.splice(0, 500);
    for (const [s, buffer] of looks) this.compare(s, buffer);
    if ((rolls || this.asked[0]?.due !== undefined) && !this.soon) this.soon = frame(() => this.refresh());
  }

  // ---- the wheel (scroll.js) ----
  // While it turns, each picture is compared with the one before, by numbers for 32 pixels in a row at a time. It is shown when
  // that is known, so a copy is made: another one may have come by then.
  turn({turn, show, x, y, away, how}) {
    const s = this.shown.get(show);
    if (!s || !this.surfaces.has(s.surface)) return;
    s.panes ??= new Panes();
    s.panes.at(x + s.x, y + s.y).turn(turn, performance.now(), away, how);
    s.pointer = Math.floor((x + s.x) / 32);
    if (!this.soon) this.soon = frame(() => this.refresh());
  }
  forget_rows(s) {
    s?.still?.destroy();
    if (s) s.still = s.rows = null;
  }
  look_at_rows(encoder, s) {
    const {texture} = this.surfaces.get(s.surface), {width, height, format} = texture, strips = Math.ceil(width / 32), bytes = strips * height * 4;
    if (s.still?.width !== width || s.still.height !== height || s.still.format !== format) {
      this.forget_rows(s);
      s.still = this.device.createTexture({size: [width, height], format, usage: GPUTextureUsage.COPY_DST | GPUTextureUsage.TEXTURE_BINDING});
    }
    s.looking = true;
    encoder.copyTextureToTexture({texture}, {texture: s.still}, [width, height]);
    const pipeline = this.helper('rows', () => this.device.createComputePipeline({layout: 'auto', compute: {module: this.shader(`
@group(0) @binding(0) var t: texture_2d<f32>;
@group(0) @binding(1) var<storage, read_write> rows: array<u32>;
@compute @workgroup_size(4, 16) fn main(@builtin(global_invocation_id) at: vec3<u32>) {
    let size = textureDimensions(t);
    if (at.x * 32 >= size.x || at.y >= size.y) { return; }
    var n = 2166136261u;
    for (var x = at.x * 32; x < min(at.x * 32 + 32, size.x); x++) {
        n = (n ^ pack4x8unorm(textureLoad(t, vec2(x, at.y), 0))) * 16777619u;
        n ^= n >> 15;
    }
    rows[at.x * size.y + at.y] = n;
}
`)}}));
    const between = this.device.createBuffer({size: bytes, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_SRC});
    const buffer = this.device.createBuffer({size: bytes, usage: GPUBufferUsage.MAP_READ | GPUBufferUsage.COPY_DST});
    const pass = encoder.beginComputePass();
    pass.setPipeline(pipeline);
    pass.setBindGroup(0, this.device.createBindGroup({layout: pipeline.getBindGroupLayout(0), entries: [{binding: 0, resource: s.still.createView()}, {binding: 1, resource: {buffer: between}}]}));
    pass.dispatchWorkgroups(Math.ceil(strips / 4), Math.ceil(height / 16));
    pass.end();
    encoder.copyBufferToBuffer(between, 0, buffer, 0, bytes);
    return {buffer, between, height, still: s.still};
  }
  async compare(s, {buffer, between, height, still}) {
    try {
      await buffer.mapAsync(GPUMapMode.READ);
      const rows = new Uint32Array(buffer.getMappedRange()).slice(), pane = s.panes.current, now = performance.now();
      if (s.still !== still) return;  // it is not shown any more, or has another size
      if (s.rows?.length === rows.length) {
        const {by, left, right, top, bottom, changed} = found_moved(s.rows, rows, height, Math.min(s.pointer, rows.length / height - 1));
        if (by) pane.went_by(by, [left * 32, top, Math.min(right * 32, still.width), bottom], now);
        else if (changed > 0.3) pane.redrawn(now);
      }
      s.rows = rows;
      const e = this.device.createCommandEncoder();
      this.paint(e, s, pane.step(now));
      this.device.queue.submit([e.finish()]);
    } catch (e) {
      this.tell(`rows: ${e.message}`);
    } finally {
      s.looking = false;
      buffer.destroy();
      between.destroy();
    }
  }
  put({surface, picture, serial, width, height, parts}) {
    const all = this.kept.get(picture) ?? [];
    // Said again: nothing is new, whatever it says. Outside of what was new in it then, it may be empty.
    if (serial <= all.heard && this.surfaces.has(surface)) return;
    const one = all.find(p => p.serial >= serial) ?? all.at(-1);
    if (!one) return;
    all.heard = Math.max(all.heard ?? 0, one.serial);
    for (const q of all) if (q.serial <= one.serial) q.seen = true;
    const p = one.texture;
    width = Math.min(width, p.width), height = Math.min(height, p.height);
    this.pace.most = Math.max(0, (Math.min(Gpu.most, Gpu.room / (p.width * p.height * 8)) - 4) * 16);
    let s = this.surfaces.get(surface);
    if (!s || s.texture.width !== width || s.texture.height !== height || s.texture.format !== p.format) {
      s?.texture.destroy();
      s = {texture: this.device.createTexture({size: [width, height], format: p.format, usage: GPUTextureUsage.COPY_SRC | GPUTextureUsage.COPY_DST | GPUTextureUsage.TEXTURE_BINDING})};
      this.surfaces.set(surface, s);
      parts = [];
    }
    for (let [l, t, r, b] of parts.length ? parts : [[0, 0, width, height]]) {
      l = Math.max(0, l), t = Math.max(0, t), r = Math.min(width, r), b = Math.min(height, b);
      if (l >= r || t >= b) continue;
      this.commands.copyTextureToTexture({texture: p, origin: [l, t]}, {texture: s.texture, origin: [l, t]}, [r - l, b - t]);
      this.changed(surface, [l, t, r, b]);
    }
  }
  show({show, canvas, surface, x, y, width, height, opaque}) {
    let s = this.shown.get(show);
    if (canvas) this.shown.set(show, s = {canvas, context: canvas.getContext('webgpu')});
    if (s) Object.assign(s, {surface, x, y, width, height, opaque});
  }
  // moved: by how many pixels the part of it that scrolls is moved down.
  paint(encoder, seen, moved = 0) {
    const {canvas, context, surface, x, y, width, height, opaque} = seen, s = seen.still ? {texture: seen.still} : this.surfaces.get(surface), d = this.device;
    if (!s) return;
    const area = moved && seen.panes.current.area || [0, 0, 0, 0];
    const format = navigator.gpu.getPreferredCanvasFormat();
    if (seen.configured !== opaque) context.configure({device: d, format, alphaMode: opaque ? 'opaque' : 'premultiplied'}), seen.configured = opaque;
    if (canvas.width !== width || canvas.height !== height) canvas.width = width, canvas.height = height;
    const pipeline = this.helper('show', () => {
      const module = this.shader(Gpu.whole + `@group(0) @binding(0) var t: texture_2d<f32>;
struct Place { at: vec4<i32>, area: vec4<i32> }
@group(0) @binding(1) var<uniform> place: Place;
@fragment fn fragment(@builtin(position) p: vec4<f32>) -> @location(0) vec4<f32> {
    var spot = vec2<i32>(p.xy) + place.at.xy;
    let area = place.area;
    if (all(spot >= area.xy) && all(spot < area.zw)) {
        spot.y -= place.at.z;
        // What comes into view has the colour that most of the row next to it has. If none has, as in a map, what was there stays.
        if (spot.y < area.y || spot.y >= area.w) {
            let y = clamp(spot.y, area.y, area.w - 1);
            var most = vec4<f32>(0.0);
            var n = 0;
            for (var i = 0; i < 24; i++) {
                let c = textureLoad(t, vec2(area.x + (area.z - area.x) * (2 * i + 1) / 48, y), 0);
                if (n == 0) { most = c; }
                n += select(-1, 1, all(c == most));
            }
            n = 0;
            for (var i = 0; i < 24; i++) { n += select(0, 1, all(textureLoad(t, vec2(area.x + (area.z - area.x) * (2 * i + 1) / 48, y), 0) == most)); }
            if (n >= 12) { return most; }
            spot.y += place.at.z;
        }
    }
    return textureLoad(t, spot, 0);
}
`);
      return d.createRenderPipeline({layout: 'auto', vertex: {module}, fragment: {module, targets: [{format}]}});
    });
    const at = this.temporary(32, GPUBufferUsage.UNIFORM, true);
    new Int32Array(at.getMappedRange()).set([x, y, moved, 0, ...area]);
    at.unmap();
    const pass = encoder.beginRenderPass({colorAttachments: [{view: context.getCurrentTexture().createView(), loadOp: 'clear', storeOp: 'store'}]});
    pass.setPipeline(pipeline);
    pass.setBindGroup(0, d.createBindGroup({layout: pipeline.getBindGroupLayout(0), entries: [{binding: 0, resource: s.texture.createView()}, {binding: 1, resource: {buffer: at}}]}));
    pass.draw(3);
    pass.end();
  }

  short = [];  // numbers for this submission only
  pace = new Pace();
  times = [];  // when the last pictures were shown, to look at from outside: tests/x64/webgpu/video.mjs
}

importScripts(`scroll.js${self.location.search}`, `pace.js${self.location.search}`);  // what the wheel moves, and when pictures are shown

// Messages that may come in another order, some of them over UDP by way of the page: driver/webgpu/link.cpp says what is in them. All
// that came before the first one has come over the socket before.
class Loose {
  static is(data) { return typeof data !== 'string' && data.byteLength >= 12 && new Uint32Array(data, 0, 1)[0] === 0xFFFFFFFF; }
  constructor(give) { Object.assign(this, {give, next: 0, early: new Map(), last: Promise.resolve(), rest: []}); }
  take(data) {
    const [, number] = new Uint32Array(data, 0, 2);
    if (number < this.next || this.early.has(number)) return;
    this.early.set(number, data);
    for (let one; (one = this.early.get(this.next)); ++this.next) {
      this.early.delete(this.next);
      const [size] = new Uint32Array(one, 8, 1);
      this.last = this.last.then(async () => this.give(size ? await this.unpack(new Uint8Array(one, 12), size) : one.slice(12)))
        .catch(error => console.error('gpu.js', error));
    }
  }
  async unpack(data, size) {
    if (!this.from) {
      const stream = new DecompressionStream('deflate-raw');
      this.into = stream.writable.getWriter(), this.from = stream.readable.getReader();
    }
    const whole = new Uint8Array(size);
    this.into.write(data).catch(() => {});
    this.into.write(new Uint8Array([0, 0, 255, 255])).catch(() => {});  // what is left out at the end of each
    for (let at = 0; at < size;) {
      const {value, done} = await this.from.read();
      if (done) throw new Error('it ends too early');
      whole.set(value, at);
      at += value.length;
    }
    return whole.buffer;
  }
}

// The page starts one of these for each program that draws, with the address to get the lists from. What it says after that is
// what is to be seen of the program's pictures.
const early = [];
self.onmessage = async ({data: {address, ways, tabs}}) => {
  let gpu;
  const number = Number(address.match(/\/(\d+)(\?|$)/)[1]);
  if (tabs) {
    const channel = new BroadcastChannel('dockernt-gpu');
    channel.onmessage = ({data}) => { if (data.tab && (data.gpu ?? number) === number) gpu ? gpu.page(data) : early.push(data); };
    channel.postMessage({begun: number});
  }
  let socket;
  const waiting = [];
  const loose = new Loose(m => gpu ? gpu.take(m) : waiting.push(m));
  const from_page = data => {
    if (data.part) loose.take(data.part);
    else if (data.loose) socket.send('loose\n');
    else gpu.page(data);
  };
  self.onmessage = ({data}) => gpu || data.part ? from_page(data) : early.push(data);
  const connect = () => new Promise((good, bad) => {
    socket = new WebSocket(address);
    socket.binaryType = 'arraybuffer';
    socket.onopen = good;
    socket.onerror = socket.onclose = () => bad(new Error('no connection'));
    socket.onmessage = ({data}) => Loose.is(data) ? loose.take(data) : gpu ? gpu.take(data) : waiting.push(data);
  });
  try {
    // A phone's network fails now and then. The program waits, but not for long: a browser that got no GPU does without from then on.
    for (let tries = 1; ; ++tries) try {
      await connect();
      break;
    } catch (e) {
      if (tries === 4) throw e;
      await new Promise(r => setTimeout(r, 300 * tries));
    }
    socket.onclose = () => {
      self.postMessage('ended');
      self.close();
    };
    gpu = await Gpu.open(m => { if (socket.readyState === WebSocket.OPEN) socket.send(m); }, number, socket.extensions.includes('permessage-deflate'), ways);
    gpu.number = number;
    self.postMessage({ways: gpu.ways});
    self.gpu = gpu;  // to look at from outside: tests/x64/webgpu/video.mjs
    gpu.device.lost.then(({reason, message}) => {
      gpu.tell(`the GPU is lost: ${reason}, ${message}`);
      self.postMessage({lost: message || reason});
      socket.close();
    });
    for (const m of waiting) gpu.take(m);
    for (const m of early) from_page(m);
  } catch (e) {
    console.error('gpu.js', e);
    socket.close();
    self.postMessage('ended');
    self.close();
  }
};
