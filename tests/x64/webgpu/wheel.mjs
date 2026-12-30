// What a program draws with the GPU goes with the wheel before the program has done it: gpu.js and scroll.js in a real browser. The
// program is made here. It scrolls 400 ms late and in steps, as browsers do; a toolbar and a list at the side stay where they are.
//   node tests/x64/webgpu/wheel.mjs [folder that has node_modules/playwright]
import {strict as assert} from 'node:assert';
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
const W = 512, H = 400, AWAY = 400;
try {
  const page = await (await browser.newContext({viewport: {width: W, height: H}})).newPage();
  page.on('pageerror', e => { throw e; });
  page.on('console', m => console.log(`[gpu.js] ${m.text()}`));
  page.on('worker', w => w.on('console', m => console.log(`[worker] ${m.text()}`)));
  await page.route('http://127.0.0.1/**', r => r.fulfill(r.request().url().endsWith('gpu.js')
    ? {contentType: 'text/javascript', body: socket + fs.readFileSync(path.join(root, 'web/desktop/gpu.js'), 'utf8')}
    : r.request().url().endsWith('scroll.js') ? {contentType: 'text/javascript', body: fs.readFileSync(path.join(root, 'web/desktop/scroll.js'), 'utf8')}
    : r.request().url().endsWith('pace.js') ? {contentType: 'text/javascript', body: fs.readFileSync(path.join(root, 'web/desktop/pace.js'), 'utf8')}
    : {contentType: 'text/html', body: '<!doctype html><body style="margin:0;background:#202020"><canvas style="display:block"></canvas>'}));
  await page.goto('http://127.0.0.1/');
  await page.evaluate(async ([W, H, AWAY]) => {
    const worker = new Worker('gpu.js'), program = new BroadcastChannel('pntgpu'), text = new TextEncoder();
    const ready = new Promise(done => { worker.onmessage = ({data}) => data === 'ready' ? done() : data.ways || console.log(data); });
    worker.postMessage({address: 'ws://127.0.0.1/gpu/1'});
    await ready;
    const put = (op, ...words) => [op, 8 + words.length * 4, ...words];
    const json = text.encode(JSON.stringify({k: 'texture', id: 1, d: {size: [W, H], format: 'bgra8unorm', usage: 0x17}}));
    const padded = new Uint8Array(json.length + 3 & ~3);
    padded.set(json);
    let submission = 0, serial = 0, by = 1000;
    const submit = words => {
      const all = new Uint32Array(words.length + 4);
      all.set(words);
      all.set(put(26, ++submission, 0), words.length);
      program.postMessage(all.buffer);
    };
    submit(put(1, json.length, ...new Uint32Array(padded.buffer)));
    window.draw = () => {
      const pixels = new Uint32Array(W * H);
      for (let y = 0; y < H; ++y) for (let x = 0; x < W; ++x) {
        const n = y + by;  // each row of the page says which it is, from x = 100 on
        pixels[y * W + x] = y < 40 ? 0xFF404040 + (x >> 4) : x < 64 ? 0xFF802000 + (y >> 3) : x >= 100 && x < 110 ? 0xFF000000 + n * 16
          : (x >> 3) * 7 % 5 && n % 20 < 10 && x > 120 && x < 380 ? 0xFF000000 | Math.imul(n * 64 + (x >> 3), 2654435761) >>> 8 : 0xFFFFFFFF;
      }
      const words = new Uint32Array(13 + pixels.length + 8);
      words.set(put(23, 1, 0, 0, 0, 0, W, H, 1, W * 4, H, W * H * 4));
      words[1] = 52 + W * H * 4;
      words.set(pixels, 13);
      words.set(put(30, 1, 0, W, H, 7, ++serial), 13 + pixels.length);
      submit(words);
      worker.postMessage({kept: true, surface: 1, picture: 7, serial, width: W, height: H, parts: []});
    };
    draw();
    const canvas = document.querySelector('canvas').transferControlToOffscreen();
    worker.postMessage({show: 'a', canvas, surface: 1, x: 0, y: 0, width: W, height: H, opaque: true}, [canvas]);
    window.wheel = (turn, does = true, x = 300) => {
      worker.postMessage({turn, show: 'a', x, y: 200, away: AWAY});
      if (does) for (let n = 0; n < 5; ++n) setTimeout(() => { by -= turn / 6; draw(); }, AWAY + n * 30);
    };
    // A finger, on a program that scrolls exactly as far by itself.
    window.finger = (from, to) => {
      for (let n = 0; n < 10; ++n) setTimeout(() => {
        worker.postMessage({turn: (to - from) / 10, show: 'a', x: 300, y: 200, away: AWAY, how: {finger: true, own: true}});
        const sent = performance.timeOrigin + performance.now();
        setTimeout(() => { by -= (to - from) / 10; draw(); worker.postMessage({answered: sent}); }, AWAY);
      }, n * 20);
    };
  }, [W, H, AWAY]);
  // Which row of the page is seen at y = 200, and whether the rest is as it is to be.
  const seen = async () => {
    const png = (await page.screenshot({type: 'png'})).toString('base64');
    return await page.evaluate(async ([png, W, H]) => {
      const c = new OffscreenCanvas(W, H).getContext('2d');
      c.drawImage(await createImageBitmap(await (await fetch('data:image/png;base64,' + png)).blob()), 0, 0);
      const at = (x, y) => { const [r, g, b] = c.getImageData(x, y, 1, 1).data; return r << 16 | g << 8 | b; };
      return {row: at(105, 200) / 16 - 200, still: at(200, 20) === 0x404040 + (200 >> 4) && at(30, 300) === 0x802000 + (300 >> 3)};
    }, [png, W, H]);
  };
  const wait = ms => page.waitForTimeout(ms);
  await wait(500);
  assert.deepEqual(await seen(), {row: 1000, still: true});
  await page.evaluate(() => wheel(-120));
  await wait(150);
  assert.equal((await seen()).row, 1000, 'nobody knows yet how far it goes');
  await wait(2000);
  assert.equal((await seen()).row, 1100);
  for (const turn of [-120, 120]) {
    const from = (await seen()).row, to = from - turn / 1.2, went = [];
    const began = Date.now();
    await page.evaluate(turn => wheel(turn), turn);
    while (Date.now() - began < 1500) went.push([Date.now() - began, await seen()]);
    const early = went.filter(([t]) => t < AWAY);
    console.log(`from ${from} to ${to}: ${went.map(([t, s]) => `${t} ms ${s.row}`).slice(0, 14).join(', ')}`);
    assert.ok(early.some(([, s]) => s.row === to), 'it is there before the program has done anything');
    assert.ok(went.every(([, s]) => s.still), 'the rest stays where it is');
    for (let i = 1; i < went.length; ++i) assert.ok((went[i][1].row - went[i - 1][1].row) * -turn >= 0, 'it never goes back');
    assert.equal(went.at(-1)[1].row, to);
  }
  const place = (await seen()).row;
  await page.evaluate(() => finger(300, 200));
  await wait(260);
  assert.deepEqual(await seen(), {row: place + 100, still: true}, 'the page is where the finger is');
  await wait(1500);
  assert.equal((await seen()).row, place + 100);
  await page.evaluate(() => finger(200, 300));
  await wait(2000);
  // The pointer is where the page has nothing: there it has to be learnt anew.
  await page.evaluate(() => wheel(-120, true, 480));
  await wait(2000);
  const empty = (await seen()).row;
  await page.evaluate(() => wheel(-120, true, 480));
  await wait(330);
  assert.equal((await seen()).row, empty + 100, 'it moves where the page is empty, too');
  await wait(1700);
  await page.evaluate(() => wheel(240, true, 480));
  await wait(2500);
  // At the end of the page: it goes back, and does not try again.
  await page.evaluate(() => wheel(-120, false));
  await wait(2000);
  assert.equal((await seen()).row, 1100);
  await page.evaluate(() => wheel(-120, false));
  for (let i = 0; i < 5; ++i) assert.equal((await seen()).row, 1100);
  console.log('PASS: the wheel and a finger move what a program draws before the program does it');
} finally {
  await browser.close();
}
