// Phones give no bytes of the pictures that their video chips decode, only pictures that the GPU can draw. Whether gpu.js finds that
// out, gets the right colors that way, and leaves videos to the server when nothing works. A real browser that is made to do so.
//   node tests/x64/webgpu/phone.mjs [folder that has node_modules/playwright]
import {createRequire} from 'node:module';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const {chromium} = createRequire(path.resolve(process.argv[2] ?? '.', 'x.js'))('playwright');
const browser = await chromium.launch({channel: process.env.CHROME_CHANNEL ?? 'chromium', args: [
  '--use-gl=angle', '--use-angle=swiftshader', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-features=Vulkan',
  '--enable-unsafe-webgpu', '--enable-unsafe-swiftshader', '--disable-dev-shm-usage']});
const socket = `self.WebSocket = class {
  static OPEN = 1; readyState = 1; extensions = '';
  constructor() { setTimeout(() => this.onopen()); }
  send(m) { if (typeof m === 'string') this.text = m; else console.log(new TextDecoder().decode(m.subarray(8))); }
  close() {}
};
`;
const closed = `Object.defineProperty(VideoFrame.prototype, 'format', {get: () => null});
VideoFrame.prototype.copyTo = async () => { throw new Error('no bytes'); };
`;
// As when bytes come, but not those of the picture.
const empty = `VideoFrame.prototype.copyTo = async () => [];
`;
const blind = `GPUQueue.prototype.copyExternalImageToTexture = () => {};
`;
// H.264 is not in every build of Chromium.
const cases = {'a computer': ['', 'planes'], 'a phone': [closed, 'drawn'], 'a phone that gives other bytes': [empty, 'drawn'], 'a phone where nothing works': [closed + blind, undefined]};
let failed = 0;
try {
  for (const [name, [before, want]] of Object.entries(cases)) {
    const page = await (await browser.newContext()).newPage();
    const said = [];
    page.on('pageerror', e => said.push(String(e)));
    page.on('worker', w => w.on('console', m => said.push(m.text())));
    await page.route('http://127.0.0.1/**', r => {
      const script = new URL(r.request().url()).pathname.match(/\w+\.js$/)?.[0];
      if (!script) return r.fulfill({contentType: 'text/html', body: '<!doctype html>'});
      return r.fulfill({contentType: 'text/javascript', body: (script === 'gpu.js' ? socket + before : '') + fs.readFileSync(path.join(root, 'web/desktop', script), 'utf8')});
    });
    await page.goto('http://127.0.0.1/');
    const ways = await page.evaluate(() => new Promise(done => {
      window.worker = new Worker('gpu.js');
      worker.onmessage = ({data}) => done(data.ways ?? String(data));
      worker.postMessage({address: 'ws://127.0.0.1/gpu/1'});
    }));
    // Each sample once more, all the way into textures.
    const off = await page.workers()[0].evaluate(async () => {
      let most = 0;
      for (const [codec, way] of gpu.ways.entries()) if (way) {
        const frame = await new Promise((output, error) => {
          const d = new VideoDecoder({output, error});
          d.configure({codec: VIDEO[codec]});
          d.decode(new EncodedVideoChunk({type: 'key', timestamp: 0, data: Uint8Array.from(atob(SAMPLES[codec]), c => c.charCodeAt(0))}));
          d.flush();
        });
        const seen = await gpu.sample(await gpu.planes(frame, way));
        frame.close();
        console.log(`${VIDEO[codec]} ${way}: ${seen.join(' | ')}, space ${JSON.stringify(frame.colorSpace)}`);
        most = Math.max(most, ...seen.flatMap((side, i) => side.map((v, k) => Math.abs(v - SAMPLE[i][k]))));
      }
      return most;
    });
    const good = Array.isArray(ways) && ways[0] === want && ways[2] === want && (ways[1] === want || ways[1] === undefined) && off <= 4;
    for (const s of said) console.log(`  ${s}`);
    console.log(`${good ? 'PASS' : 'FAIL'}: ${name}: VP9, H.264 and AV1 come ${JSON.stringify(ways)}, at most ${off} off`);
    failed |= !good;
    await page.close();
  }
} finally {
  await browser.close();
}
process.exit(Number(failed));
