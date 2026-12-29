// Pages of Edge and Chrome that draw with WebGL. Whenever the desktop's page is loaded again, all programs lose the GPU. The browsers would let
// such a page have no more WebGL ("Web page caused context loss and was blocked"), if the kernel did not tell them otherwise (boot.cpp).
//   DIR=(the installed Windows) node webgl.mjs ADDRESS COOKIE
import {spawn, spawnSync} from 'node:child_process';
import {createRequire} from 'node:module';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..'), dir = process.env.DIR, pages = path.join(dir, 'out/webgl');
const [address, cookie] = process.argv.slice(2);
const {chromium} = createRequire(path.join(process.cwd(), 'x.js'))('playwright');
let failed = 0;
const result = (good, what) => { console.log(`${good ? 'PASS' : 'FAIL'}  ${what}`); if (!good) failed = 1; };
const wait = ms => new Promise(r => setTimeout(r, ms));

fs.mkdirSync(pages, {recursive: true});
for (const name of ['Edge', 'Chrome']) fs.writeFileSync(path.join(pages, `${name}.html`), `<!doctype html><title>WebGL ${name}</title><body style="margin:0"><canvas width="600" height="400"></canvas><canvas width="200" height="400"></canvas><canvas width="200" height="400"></canvas><script>
const canvas = document.querySelector('canvas'), say = what => fetch('/gl?' + encodeURIComponent('${name} ' + what));
canvas.addEventListener('webglcontextcreationerror', e => say('none: ' + e.statusMessage));
canvas.addEventListener('webglcontextlost', e => { e.preventDefault(); say('lost'); });
canvas.addEventListener('webglcontextrestored', () => say('restored'));
const gl = canvas.getContext('webgl');
const two = document.createElement('canvas');
two.addEventListener('webglcontextcreationerror', e => say('no WebGL 2: ' + e.statusMessage));
if (two.getContext('webgl2')) say('has WebGL 2');
if (window.RTCPeerConnection) say('has WebRTC');
// A drawing that moves, and whether it is in step with the display: how much of the pictures begins a whole number of the display's later.
// The second one goes to the display by a way of its own.
const [, flat, quick] = [...document.querySelectorAll('canvas')].map((c, i) => i && c.getContext('2d', {desynchronized: i === 2})), begins = [];
(function move(t) {
  flat.fillStyle = '#000', flat.fillRect(0, 0, 200, 400);
  flat.fillStyle = '#f0f', flat.fillRect(50, begins.length * 4 % 300, 100, 100);
  quick.fillStyle = '#000', quick.fillRect(0, 0, 200, 400);
  quick.fillStyle = '#0ff', quick.fillRect(50, begins.length * 4 % 300, 100, 100);
  begins.push(t);
  if (begins.length === 300) {
    const steps = begins.slice(60).map((t, i) => (t - begins[59 + i]) * .06), off = steps.map(s => Math.abs(s - Math.round(s))).sort((a, b) => a - b);
    say('moves: ' + Math.round(steps.length / steps.reduce((a, b) => a + b) * 60) + ' a second, ' + Math.round(off.filter(o => o < .15).length / off.length * 100) + '% in step, the worst ' + off.at(-1).toFixed(2));
  }
  requestAnimationFrame(move);
})(performance.now());
if (gl) {
  let frames = 0;
  (function draw() {
    gl.clearColor(0, .5 + .5 * Math.sin(frames / 20), 0, 1), gl.clear(gl.COLOR_BUFFER_BIT);
    if (++frames === 30) say(gl.isContextLost() ? 'draws nothing' : 'draws');
    requestAnimationFrame(draw);
  })();
}
</script>`);
const heard = path.join(dir, 'out/webgl.log');
const server = spawn('python3', ['-m', 'http.server', '8097', '--bind', '127.0.0.1', '--directory', pages], {stdio: ['ignore', 'ignore', fs.openSync(heard, 'w')]});
const said = () => [...fs.readFileSync(heard, 'utf8').matchAll(/gl\?(\S+)/g)].map(m => decodeURIComponent(m[1]));

const browser = await chromium.launch({channel: 'chromium', args: [
  '--use-gl=angle', '--use-angle=swiftshader', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-features=Vulkan',
  '--enable-unsafe-webgpu', '--enable-unsafe-swiftshader', '--disable-dev-shm-usage']});
try {
  const context = await browser.newContext({viewport: {width: 1280, height: 800}});
  await context.addCookies([{name: 'webnt', value: cookie, url: address}]);
  const page = await context.newPage();
  // What the GPUs of many phones have. Direct3D asks for more, and must still be there in full.
  await page.route('**/gpu.js*', async r => {
    const response = await r.fetch(), whole = await response.text(), less = whole.replace(/const WANTED = \[[^\]]*\]/, "const WANTED = ['depth32float-stencil8', 'indirect-first-instance', 'rg11b10ufloat-renderable']");
    result(less !== whole, 'the page sees a phone\'s GPU');
    await r.fulfill({response, body: less});
  });
  const look = async () => {
    await page.goto(`${address}?gpu=any`);
    await page.waitForFunction(() => Number(document.documentElement.dataset.pictures) > 0, null, {timeout: 60000});
  };
  const run = (...what) => spawnSync('python3', [path.join(root, 'scripts/desktop_picture.py'), 'test', path.join(dir, 'out/webgl.png'), '--size', '1280x800', '--settle', '0', '--wait', '1', '--run', what.join('\t')], {stdio: 'ignore'});
  const open = (name, program, url) => run(program, '--no-first-run', '--no-default-browser-check', '--start-maximized', `--user-data-dir=C:\\Users\\Public\\${name}webgl`, url);
  const picture = async what => console.log(`[picture ${what}]\n${(await page.screenshot({type: 'jpeg', quality: 60})).toString('base64').replace(/.{4000}/g, '$&\n')}\n[end of ${what}]`);
  const until = async (what, ms = 40000) => { for (const end = Date.now() + ms; Date.now() < end; await wait(250)) if (what()) return true; return false; };
  await look();
  for (const [name, program] of [['Edge', 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe'], ['Chrome', 'C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe']]) {
    await wait(2000);
    open(name, program, `http://127.0.0.1:8097/${name}.html`);
    await until(() => said().includes(`${name} draws`), 90000);
    await until(() => said().some(s => s.startsWith(`${name} moves`)));
    const [purple, blue] = await page.evaluate(async png => {
      const image = await createImageBitmap(await (await fetch('data:image/png;base64,' + png)).blob()), c = new OffscreenCanvas(image.width, image.height).getContext('2d');
      c.drawImage(image, 0, 0);
      const {data} = c.getImageData(0, 0, image.width, image.height);
      const n = [0, 0];
      for (let i = 0; i < data.length; i += 4) if (data[i + 2] > 200) n[0] += data[i] > 200 && data[i + 1] < 60, n[1] += data[i] < 60 && data[i + 1] > 200;
      return n;
    }, (await page.screenshot({type: 'png'})).toString('base64'));
    result(purple > 4000 && blue > 4000, `${name} shows drawings that move: ${purple} and ${blue} pixels; ${said().findLast(s => s.startsWith(`${name} moves`))}`);
    for (const what of ['WebGL 2', 'WebRTC']) result(said().includes(`${name} has ${what}`), `${name} has ${what}: ${JSON.stringify(said().filter(s => s.startsWith(name)))}`);
    for (let i = 0; i < 3; ++i) {  // twice the page is loaded again, and once the GPU goes by itself
      const lost = said().filter(s => s === `${name} lost`).length;
      if (i !== 1) await look();
      else for (const w of page.workers().filter(w => w.url().includes('gpu.js'))) await w.evaluate(() => { self.gpu?.device.destroy(); }).catch(() => {});
      await until(() => said().filter(s => s === `${name} lost`).length > lost, 15000);
      await wait(4000);
    }
    const from = said().length;
    open(name, program, `http://127.0.0.1:8097/${name}.html?again`);
    await until(() => said().slice(from).some(s => s === `${name} draws` || s.startsWith(`${name} none`)));
    await picture(name);
    const now = said().slice(from);
    result(now.includes(`${name} draws`), `${name}: a page still has WebGL after the GPU was lost three times: ${JSON.stringify(said().filter(s => s.startsWith(name)))}`);
    run('taskkill.exe', '/f', '/im', path.win32.basename(program));
  }
} finally {
  await browser.close();
  server.kill();
}
process.exit(failed);
