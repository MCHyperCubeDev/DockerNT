// The page hears of a program's pictures over another connection than the pictures come, later when it is far away. Whatever has
// been drawn meanwhile, what was new in each picture has to be seen. gpu.js in a real browser; what would come from pntgpu is made here.
//   node tests/x64/webgpu/late.mjs [folder that has node_modules/playwright]
import {createRequire} from 'node:module';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const {chromium} = createRequire(path.resolve(process.argv[2] ?? '.', 'x.js'))('playwright');
const browser = await chromium.launch({channel: process.env.CHROME_CHANNEL ?? 'chromium', args: [
  '--use-gl=angle', '--use-angle=swiftshader', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-features=Vulkan',
  '--enable-unsafe-webgpu', '--enable-unsafe-swiftshader', '--disable-dev-shm-usage']});
// Instead of the gateway: what the page posts to the channel comes out of the worker's socket.
const socket = `self.WebSocket = class {
  static OPEN = 1; readyState = 1; extensions = '';
  constructor() { new BroadcastChannel('pntgpu').onmessage = ({data}) => this.onmessage({data}); setTimeout(() => this.onopen()); }
  send(m) { if (typeof m === 'string') postMessage('ready'); else if (new Uint32Array(m.buffer, 0, 1)[0] === 4) postMessage(new TextDecoder().decode(m.subarray(8))); }
  close() {}
};
`;
let failed = 0;
try {
  const page = await (await browser.newContext({viewport: {width: 320, height: 200}})).newPage();
  page.on('pageerror', e => console.log(`[page] ${e}`));
  page.on('worker', w => w.on('console', m => console.log(`[worker] ${m.text()}`)));
  await page.route('http://127.0.0.1/**', r => r.fulfill(r.request().url().endsWith('gpu.js')
    ? {contentType: 'text/javascript', body: socket + fs.readFileSync(path.join(root, 'web/desktop/gpu.js'), 'utf8')}
    : r.request().url().endsWith('scroll.js') ? {contentType: 'text/javascript', body: fs.readFileSync(path.join(root, 'web/desktop/scroll.js'), 'utf8')}
    : r.request().url().endsWith('pace.js') ? {contentType: 'text/javascript', body: fs.readFileSync(path.join(root, 'web/desktop/pace.js'), 'utf8')}
    : {contentType: 'text/html', body: '<!doctype html><body style="margin:0;background:#202020"><canvas></canvas>'}));
  await page.goto('http://127.0.0.1/');
  const said = await page.evaluate(async () => {
    const worker = new Worker('gpu.js'), said = [];
    const ready = new Promise(done => { worker.onmessage = ({data}) => data === 'ready' ? done() : data.ways || said.push(data); });
    worker.postMessage({address: 'ws://127.0.0.1/gpu/1'});
    await ready;
    const program = new BroadcastChannel('pntgpu'), text = new TextEncoder();
    const put = (op, ...words) => [op, 8 + words.length * 4, ...words];
    const json = j => {
      const s = text.encode(JSON.stringify(j)), all = new Uint8Array(s.length + 3 & ~3);
      all.set(s);
      return put(1, s.length, ...new Uint32Array(all.buffer));
    };
    let submission = 0;
    const submit = (...commands) => program.postMessage(new Uint32Array([...commands.flat(), ...put(26, ++submission, 0)]).buffer);
    const color = c => json({k: 'clear', of: 1, mip: 0, first: 0, count: 1, volume: false, format: 'bgra8unorm', color: c});
    const present = serial => put(30, 1, 0, 320, 200, 7, serial);
    submit(json({k: 'texture', id: 1, d: {size: [320, 200], format: 'bgra8unorm', usage: 0x17}}));
    // All of it red, then 39 pictures that are empty but for what they say is new: the program draws nothing else.
    submit(color([1, 0, 0, 1]), present(1));
    for (let n = 2; n < 41; ++n) submit(color(n === 40 ? [0, 0, 1, 1] : [0, 0, 0, 0]), present(n));
    await new Promise(done => setTimeout(done, 500));  // the page hears of them only now
    const kept = (serial, parts) => worker.postMessage({kept: true, surface: 1, picture: 7, serial, width: 320, height: 200, parts});
    const canvas = document.querySelector('canvas').transferControlToOffscreen();
    kept(1, []);
    worker.postMessage({show: 'a', canvas, surface: 1, x: 0, y: 0, width: 320, height: 200, opaque: false}, [canvas]);
    for (let n = 2; n < 40; ++n) kept(n, [[0, 0, 1, 1]]);
    kept(39, [[0, 0, 320, 200]]);  // said again
    kept(40, [[100, 50, 200, 150]]);
    await new Promise(done => setTimeout(done, 1000));
    // Sixty more a second, which the page hears of in bunches, as over an uneven line: they are shown evenly (pace.js). A press
    // shows at once what has come.
    window.bunches = (from, touch) => new Promise(done => {
      let n = 0, told = 0;
      const begun = performance.now(), timer = setInterval(() => {
        const now = performance.now() - begun;
        for (; n < now / (1000 / 60); ++n) submit(color([0, 0, 1, 1]), present(from + n));
        if (now < Math.ceil(told / 9) * 150) return;
        for (; told < n; ++told) worker.postMessage({kept: true, surface: 1, picture: 7, serial: from + told, width: 320, height: 200, parts: [], when: Math.round(told * 1000 / 60)});
        if (now > 6000) clearInterval(timer), touch && worker.postMessage({touched: true}), done(from + told);
      }, 4);
    });
    return said;
  });
  for (const s of said) console.log(`[gpu.js] ${s}`);
  const png = (await page.screenshot({type: 'png'})).toString('base64');
  const seen = await page.evaluate(async png => {
    const c = new OffscreenCanvas(320, 200).getContext('2d');
    c.drawImage(await createImageBitmap(await (await fetch('data:image/png;base64,' + png)).blob()), 0, 0);
    return [[20, 20], [150, 100], [300, 180]].map(([x, y]) => String([...c.getImageData(x, y, 1, 1).data].slice(0, 3)));
  }, png);
  const good = String(seen) === '255,0,0,0,0,255,255,0,0';
  console.log(`${good ? 'PASS' : 'FAIL'}: pictures that the page hears of late: ${seen.join(' | ')}`);
  failed = !good;
  const worker = page.workers()[0], next = await page.evaluate(() => bunches(41, false));
  const {gaps, wait} = await worker.evaluate(() => { const t = gpu.times.filter(t => t > performance.now() - 3000); return {gaps: t.slice(1).map((n, i) => n - t[i]).sort((a, b) => b - a), wait: gpu.pace.wait}; });
  const even = gaps.length > 100 && gaps[3] < 60;
  console.log(`${even ? 'PASS' : 'FAIL'}: they are shown evenly: ${gaps.length} in three seconds, the longest gaps ${gaps.slice(0, 5).map(Math.round).join(', ')} ms; they wait for ${Math.round(wait)} ms`);
  await page.evaluate(from => bunches(from, true), next);
  const left = await worker.evaluate(() => new Promise(done => setTimeout(() => done([gpu.asked.length, gpu.pace.wait]))));
  console.log(`${String(left) === '0,0' ? 'PASS' : 'FAIL'}: none waits when something is pressed: ${left}`);
  failed ||= !even || String(left) !== '0,0';
} finally {
  await browser.close();
}
process.exit(Number(failed));
