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
const VIDEO = ['vp09.00.51.08', 'avc1.640033'];  // of each Codec (driver/common/protocol.hpp)

// The bits of H.264's headers.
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

  static async open(send, number, packed) {
    const adapter = await navigator.gpu?.requestAdapter({powerPreference: 'high-performance'});
    if (!adapter) throw new Error('no WebGPU');
    const requiredLimits = {};
    for (const l of LIMITS) if (adapter.limits[l] !== undefined) requiredLimits[l] = adapter.limits[l];
    const device = await adapter.requestDevice({requiredFeatures: WANTED.filter(f => adapter.features.has(f)), requiredLimits});
    const gpu = new Gpu(device, send);
    const features = [...device.features];
    if (await Gpu.decodes(VIDEO[0])) features.push('decodes-vp9');
    if (await Gpu.decodes(VIDEO[1])) features.push('decodes-h264');
    if (device.features.has('texture-formats-tier1') && await gpu.filters('r16unorm')) features.push('norm16-filterable');
    send('webgpu\n' + features.join('\n') + (packed ? '\npacked' : '') + `\nnumber ${number}\n` + LIMITS.map(l => `${l} ${device.limits[l]}`).join('\n') + '\n');
    return gpu;
  }

  static async decodes(codec) {  // only on a secure page
    try {
      return (await VideoDecoder.isConfigSupported({codec})).supported;
    } catch {
      return false;
    }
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
          const output = f => this.decoded(f), error = e => this.undecoded(e.message);
          if (codec === 1) {
            d = new H264(output, error, stamp => this.pictures.get(stamp) === null);
          } else {
            if (!key) throw new Error('it begins in the middle');
            d = new VideoDecoder({output, error});
            d.configure({codec: VIDEO[codec], optimizeForLatency: true});
          }
          this.decoders.set(id, d);
        }
        const params = w[i + 10], data = new Uint8Array(message, i * 4 + 44 + params, w[i + 9]);
        if (codec === 1) {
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
  async decoded(frame) {
    const stamp = frame.timestamp;
    if (this.pictures.get(stamp) !== null) return frame.close();  // it has come before, or nobody wants it any more
    try {
      // As it was decoded, so that nothing is lost on the way through RGB.
      const {width, height} = frame.visibleRect, both = frame.format === 'NV12';
      if (!both && frame.format !== 'I420') throw new Error(`pictures come as ${frame.format}`);
      const w = width + 1 >> 1, h = height + 1 >> 1, layout = [{offset: 0, stride: width}, {offset: width * height, stride: both ? w * 2 : w}];
      if (!both) layout.push({offset: width * height + w * h, stride: w});
      const data = new Uint8Array(width * height + w * h * 2);
      await frame.copyTo(data, {layout});
      const color = both ? data.subarray(width * height) : new Uint8Array(w * h * 2);
      if (!both) for (let i = 0, u = width * height, v = u + w * h; i < w * h; ++i) color[i * 2] = data[u + i], color[i * 2 + 1] = data[v + i];
      if (this.pictures.has(stamp)) this.pictures.set(stamp, {width, height, data, color});
    } catch (e) {
      return this.undecoded(e.message);
    } finally {
      frame.close();
    }
    for (const [key, l] of this.late) if (l.stamp === stamp) this.fill(key, l);
    this.go();
  }
  // From here on the texture is to have this picture.
  expect([, , y, color, layer, width, height, stamp]) {
    if (this.encoder) this.device.queue.submit([this.encoder.finish()]), this.encoder = null;  // that still means what was there before
    const key = y * 4096 + layer, before = this.late.get(key);
    if (before) this.pictures.delete(before.stamp);  // nobody wanted to see it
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
    if (!to[0] || !to[1]) return;
    width = Math.min(width, p.width), height = Math.min(height, p.height);
    this.device.queue.writeTexture({texture: to[0], origin: [0, 0, layer]}, p.data, {bytesPerRow: p.width}, [width, height]);
    this.device.queue.writeTexture({texture: to[1], origin: [0, 0, layer]}, p.color, {bytesPerRow: (p.width + 1 >> 1) * 2}, [Math.min(width + 1 >> 1, to[1].width), Math.min(height + 1 >> 1, to[1].height)]);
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
  // Whether there are that many. Then the program has to wait too, which it does when it hears that nothing is done. Not for ever:
  // the page may never hear of them.
  unheard() {
    clearTimeout(this.deaf);
    this.deaf = 0;
    if (this.asked.length || performance.now() < this.goes || ![...this.kept.values()].some(all => all.length >= Gpu.most && !all[0].seen)) return false;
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
    const p = all.length && (all[0].seen || all.length >= Gpu.most) ? all.shift() : {};
    if (p.of !== of || p.texture.width !== width || p.texture.height !== height || p.texture.format !== format) {
      p.texture?.destroy();
      p.texture = this.device.createTexture({size: [width, height], format, usage: GPUTextureUsage.COPY_SRC | GPUTextureUsage.COPY_DST});
    }
    all.push(Object.assign(p, {of, serial, seen: false}));
    this.commands.copyTextureToTexture({texture: from, origin: [0, 0, layer]}, {texture: p.texture}, [width, height]);
    this.serial = serial;
  }

  page(message) {
    if (message.turn) return this.turn(message);
    this.asked.push(message);
    this.look();
    if (this.deaf) this.go();
  }
  look() {  // not while commands are being gathered: only between submissions
    if (this.encoder) return;
    const changed = new Set();
    while (this.asked.length && !(this.asked[0].serial > this.serial)) {
      const m = this.asked.shift();
      if (m.kept) this.put(m), changed.add(m.surface);
      else if (m.gone) this.surfaces.get(m.gone)?.texture.destroy(), this.surfaces.delete(m.gone);
      else if (m.hide) this.forget(this.shown.get(m.hide)), this.shown.delete(m.hide);
      else this.show(m), changed.add(m.surface);
    }
    if (changed.size) for (const s of this.shown.values()) if (changed.has(s.surface)) s.old = true;
    if (changed.size && !this.soon) this.soon = frame(() => this.refresh());
    if (this.encoder) this.device.queue.submit([this.encoder.finish()]);
    this.encoder = null;
  }
  // Once for each of the display's pictures: what came in between nobody would have seen.
  refresh() {
    this.soon = 0;
    const e = this.device.createCommandEncoder(), now = performance.now(), looks = [];
    let rolls = false;
    for (const s of this.shown.values()) {
      const pane = s.panes?.current, busy = this.surfaces.has(s.surface) && pane?.busy(now);
      if (busy) rolls = true;
      else if (s.still) this.forget(s), s.old = true;
      if (busy && !s.looking && (s.old || !s.rows)) looks.push([s, this.look_at_rows(e, s)]), s.old = false;
      else if (busy && s.still && !s.looking) this.paint(e, s, pane.step(now));
      else if (s.old && !busy) s.old = false, this.paint(e, s);
    }
    this.device.queue.submit([e.finish()]);
    for (const [s, buffer] of looks) this.compare(s, buffer);
    if (rolls && !this.soon) this.soon = frame(() => this.refresh());
  }

  // ---- the wheel (scroll.js) ----
  // While it turns, each picture is compared with the one before, by numbers for 32 pixels in a row at a time. It is shown when
  // that is known, so a copy is made: another one may have come by then.
  turn({turn, show, x, y, away}) {
    const s = this.shown.get(show);
    if (!s || !this.surfaces.has(s.surface)) return;
    s.panes ??= new Panes();
    s.panes.at(x + s.x, y + s.y).turn(turn, performance.now(), away);
    s.pointer = Math.floor((x + s.x) / 32);
    if (!this.soon) this.soon = frame(() => this.refresh());
  }
  forget(s) {
    s?.still?.destroy();
    if (s) s.still = s.rows = null;
  }
  look_at_rows(encoder, s) {
    const {texture} = this.surfaces.get(s.surface), {width, height, format} = texture, strips = Math.ceil(width / 32), bytes = strips * height * 4;
    if (s.still?.width !== width || s.still.height !== height || s.still.format !== format) {
      this.forget(s);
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
    let s = this.surfaces.get(surface);
    if (!s || s.texture.width !== width || s.texture.height !== height || s.texture.format !== p.format) {
      s?.texture.destroy();
      s = {texture: this.device.createTexture({size: [width, height], format: p.format, usage: GPUTextureUsage.COPY_SRC | GPUTextureUsage.COPY_DST | GPUTextureUsage.TEXTURE_BINDING})};
      this.surfaces.set(surface, s);
      parts = [];
    }
    for (let [l, t, r, b] of parts.length ? parts : [[0, 0, width, height]]) {
      l = Math.max(0, l), t = Math.max(0, t), r = Math.min(width, r), b = Math.min(height, b);
      if (l < r && t < b) this.commands.copyTextureToTexture({texture: p, origin: [l, t]}, {texture: s.texture, origin: [l, t]}, [r - l, b - t]);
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
        if (spot.y < area.y || spot.y >= area.w) { spot = vec2(area.x + 1, clamp(spot.y, area.y, area.w - 1)); }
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
}

importScripts(`scroll.js${self.location.search}`);  // what the wheel moves

// The page starts one of these for each program that draws, with the address to get the lists from. What it says after that is
// what is to be seen of the program's pictures.
const early = [];
self.onmessage = async ({data: {address}}) => {
  let gpu;
  self.onmessage = ({data}) => gpu ? gpu.page(data) : early.push(data);
  const socket = new WebSocket(address);
  socket.binaryType = 'arraybuffer';
  const opened = new Promise((good, bad) => { socket.onopen = good; socket.onerror = socket.onclose = () => bad(new Error('no connection')); });
  const waiting = [];
  socket.onmessage = e => gpu ? gpu.take(e.data) : waiting.push(e.data);
  try {
    await opened;
    socket.onclose = () => {
      self.postMessage('ended');
      self.close();
    };
    gpu = await Gpu.open(m => { if (socket.readyState === WebSocket.OPEN) socket.send(m); }, Number(address.match(/\d+$/)[0]), socket.extensions.includes('permessage-deflate'));
    self.gpu = gpu;  // to look at from outside: tests/x64/webgpu/traffic.mjs
    gpu.device.lost.then(() => socket.close());
    for (const m of waiting) gpu.take(m);
    for (const m of early) gpu.page(m);
  } catch (e) {
    console.error('gpu.js', e);
    socket.close();
    self.postMessage('ended');
    self.close();
  }
};
