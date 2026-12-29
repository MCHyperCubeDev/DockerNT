// Pages of Edge that draw with WebGL. Whenever the desktop's page is loaded again, all programs lose the GPU, and Edge lets a site
// that lost it twice within two minutes have no more WebGL ("Web page caused context loss and was blocked").
//   DIR=(the installed Windows) node webgl.mjs ADDRESS COOKIE
import {spawn, spawnSync} from 'node:child_process';
import {createRequire} from 'node:module';
import fs from 'node:fs';
import net from 'node:net';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..'), dir = process.env.DIR, pages = path.join(dir, 'out/webgl');
const [address, cookie] = process.argv.slice(2);
const {chromium} = createRequire(path.join(process.cwd(), 'x.js'))('playwright');
let failed = 0;
const result = (good, what) => { console.log(`${good ? 'PASS' : 'FAIL'}  ${what}`); if (!good) failed = 1; };
const wait = ms => new Promise(r => setTimeout(r, ms));

fs.mkdirSync(pages, {recursive: true});
for (const name of ['plain', 'flag']) fs.writeFileSync(path.join(pages, `${name}.html`), `<!doctype html><title>WebGL ${name}</title><body style="margin:0"><canvas width="600" height="400"></canvas><script>
const canvas = document.querySelector('canvas'), say = what => fetch('/gl?' + encodeURIComponent('${name} ' + what));
canvas.addEventListener('webglcontextcreationerror', e => say('none: ' + e.statusMessage));
canvas.addEventListener('webglcontextlost', e => { e.preventDefault(); say('lost'); });
canvas.addEventListener('webglcontextrestored', () => say('restored'));
const gl = canvas.getContext('webgl');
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

// The line to the server: each way takes so many milliseconds.
let way = 0;
const line = net.createServer(near => {
  const far = net.connect(Number(new URL(address).port), '127.0.0.1');
  for (const [from, to] of [[near, far], [far, near]]) {
    let last = Promise.resolve();
    const later = f => { const at = Date.now() + way; last = last.then(() => at > Date.now() ? wait(at - Date.now()) : 0).then(f); };
    from.on('data', d => later(() => to.writable && to.write(d)));
    from.on('close', () => later(() => to.destroy()));
    from.on('error', () => {});
    from.setNoDelay(true);
  }
}).listen(8124, '127.0.0.1');
const seen = 'http://127.0.0.1:8124/';

const browser = await chromium.launch({channel: 'chromium', args: [
  '--use-gl=angle', '--use-angle=swiftshader', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-features=Vulkan',
  '--enable-unsafe-webgpu', '--enable-unsafe-swiftshader', '--disable-dev-shm-usage']});
try {
  const context = await browser.newContext({viewport: {width: 1280, height: 800}});
  await context.addCookies([{name: 'webnt', value: cookie, url: seen}]);
  const page = await context.newPage();
  const look = async () => {
    await page.goto(`${seen}?gpu=any`);
    await page.waitForFunction(() => Number(document.documentElement.dataset.pictures) > 0, null, {timeout: 60000});
  };
  const run = (...what) => spawnSync('python3', [path.join(root, 'scripts/desktop_picture.py'), 'test', path.join(dir, 'out/webgl.png'), '--size', '1280x800', '--settle', '0', '--wait', '1', '--run', what.join('\t')], {stdio: 'ignore'});
  const edge = (profile, url, ...more) => run('C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe', '--no-first-run', '--no-default-browser-check', '--start-maximized', `--user-data-dir=C:\\Users\\Public\\Edge${profile}`, ...more, url);
  const picture = async what => console.log(`[picture ${what}]\n${(await page.screenshot({type: 'jpeg', quality: 60})).toString('base64').replace(/.{4000}/g, '$&\n')}\n[end of ${what}]`);
  const until = async (what, ms = 40000) => { for (const end = Date.now() + ms; Date.now() < end; await wait(250)) if (what()) return true; return false; };
  await look();
  // The page of a report (for now): whether it loses the GPU by itself when the server is far away.
  way = 200;
  edge('city', 'https://webglsamples.org/city/city.html');
  const takes = async () => { for (const worker of page.workers().filter(w => w.url().includes('gpu.js'))) console.log('[takes]', await worker.evaluate(() => {
    const g = self.gpu, of = all => { let n = 0, bytes = 0; for (const t of all) ++n, bytes += t.width ? t.width * t.height * t.depthOrArrayLayers * 4 : t.size ?? 0; return `${n}: ${(bytes / 1e6).toFixed(0)} MB`; };
    if (!g) return 'nothing';
    const made = [...g.made.values()];
    return `kept ${of([...g.kept.values()].flat().map(p => p.texture))} (${[...g.kept.values()].map(a => a.length)}), surfaces ${of([...g.surfaces.values()].map(s => s.texture))}, textures ${of(made.filter(o => o instanceof GPUTexture))}, buffers ${of(made.filter(o => o instanceof GPUBuffer))}, failures ${g.failures}`;
  }).catch(e => e.message)); };
  for (let i = 0; i < 6; ++i) await wait(10000), await takes();
  way = 0;
  await picture('city').catch(e => console.log(`no picture: ${e.message.split('\n')[0]}`));
  run('taskkill.exe', '/f', '/im', 'msedge.exe');
  for (const [name, ...more] of [['plain'], ['flag', '--disable-domain-blocking-for-3d-apis']]) {
    await wait(2000);
    edge(name, `http://127.0.0.1:8097/${name}.html`, ...more);
    await until(() => said().includes(`${name} draws`));
    for (let i = 0; i < 3; ++i) {  // twice the page is loaded again, and once the GPU goes by itself
      const lost = said().filter(s => s === `${name} lost`).length;
      if (i !== 1) await look();
      else for (const w of page.workers().filter(w => w.url().includes('gpu.js'))) await w.evaluate(() => { self.gpu?.device.destroy(); }).catch(() => {});
      await until(() => said().filter(s => s === `${name} lost`).length > lost, 15000);
      await wait(4000);
    }
    const from = said().length;
    edge(name, `http://127.0.0.1:8097/${name}.html?again`, ...more);
    await until(() => said().slice(from).some(s => s === `${name} draws` || s.startsWith(`${name} none`)));
    await picture(name);
    const now = said().slice(from);
    result(now.includes(`${name} draws`), `${name}: a page has WebGL after the desktop's page was loaded again three times: ${JSON.stringify(said().filter(s => s.startsWith(name)))}`);
    run('taskkill.exe', '/f', '/im', 'msedge.exe');
  }
} finally {
  await browser.close();
  server.kill();
  line.close();
}
process.exit(failed);
