// For now: what the page and the kernel know when a window is not whole.
export default async (page, log) => {
  for (const w of page.workers()) console.log('[why] worker', await w.evaluate(async () => {
    const g = self.gpu;
    if (!g) return 'none';
    const read = async t => {
      const b = g.device.createBuffer({size: 256 * 9, usage: 9}), e = g.device.createCommandEncoder();  // COPY_DST, MAP_READ
      for (let i = 0; i < 9; ++i) e.copyTextureToBuffer({texture: t, origin: [Math.floor(t.width * (i % 3 * 2 + 1) / 6), Math.floor(t.height * (Math.floor(i / 3) * 2 + 1) / 6)]}, {buffer: b, offset: 256 * i, bytesPerRow: 256}, [1, 1]);
      g.device.queue.submit([e.finish()]);
      await b.mapAsync(1);
      const a = new Uint32Array(b.getMappedRange());
      return Array.from({length: 9}, (_, i) => a[i * 64].toString(16)).join(' ');
    };
    const out = [`serial ${g.serial}, asked ${g.asked.length} ${JSON.stringify(g.asked[0] ?? 0)}`];
    for (const [n, s] of g.shown) out.push(`shown ${n}: surface ${s.surface} from ${s.x},${s.y} ${s.width}x${s.height} opaque ${s.opaque}`);
    for (const [n, s] of g.surfaces) out.push(`surface ${n}: ${s.texture.width}x${s.texture.height} ${s.texture.format} ${await read(s.texture)}`);
    for (const [n, all] of g.kept) for (const p of all) out.push(`kept ${n}: of ${p.of} serial ${p.serial} seen ${p.seen} heard ${all.heard} ${p.texture.width}x${p.texture.height} ${await read(p.texture)}`);
    out.push('said', ...g.said.slice(-60));
    return out.join('\n   ');
  }).catch(e => String(e)));
  console.log('[why] canvases', JSON.stringify(await page.evaluate(() => [...document.querySelectorAll('#behind canvas')].map(c => c.style.cssText))));
  const lines = log.split('\n').filter(l => /\[why\]/.test(l));
  console.log(lines.slice(0, 60).join('\n') + '\n ...\n' + lines.slice(-90).join('\n'));
};
