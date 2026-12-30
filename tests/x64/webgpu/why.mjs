// For now: what pages find missing in the desktop's Edge, asked of Edge itself.
import {spawnSync} from 'node:child_process';
import {createRequire} from 'node:module';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..'), dir = process.env.DIR;
const [address, cookie] = process.argv.slice(2);
const {chromium} = createRequire(path.join(process.cwd(), 'x.js'))('playwright');
const wait = ms => new Promise(r => setTimeout(r, ms)), say = (...all) => console.log('[why]', ...all);
const picture = async (what, page) => console.log(`[picture ${what}]\n${(await page.screenshot({type: 'jpeg', quality: 70, timeout: 20000})).toString('base64').replace(/.{4000}/g, '$&\n')}\n[end of ${what}]`);
const browser = await chromium.launch({channel: 'chromium', args: [
  '--use-gl=angle', '--use-angle=swiftshader', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-features=Vulkan',
  '--enable-unsafe-webgpu', '--enable-unsafe-swiftshader', '--disable-dev-shm-usage']});
try {
  const context = await browser.newContext({viewport: {width: 412, height: 760}, deviceScaleFactor: 1.5, isMobile: true, hasTouch: true});
  await context.addCookies([{name: 'webnt', value: cookie, url: address}]);
  const page = await context.newPage();
  await page.goto(`${address}?gpu=any`);
  await page.waitForFunction(() => Number(document.documentElement.dataset.pictures) > 0, null, {timeout: 60000});
  spawnSync('python3', [path.join(root, 'scripts/desktop_picture.py'), 'test', path.join(dir, 'out/why.png'), '--size', '618x1140', '--settle', '0', '--wait', '1', '--run',
    ['C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe', '--no-first-run', '--no-default-browser-check', '--start-maximized', '--remote-debugging-port=9333', '--user-data-dir=C:\\Users\\Public\\why', 'about:blank'].join('\t')], {stdio: 'ignore'});
  let edge;
  for (let i = 0; i < 60 && !edge; ++i) edge = await chromium.connectOverCDP('http://127.0.0.1:9333', {timeout: 10000}).catch(e => { i % 10 || say(String(e.message).slice(0, 200)); return wait(1000); });
  const inside = edge.contexts()[0], tab = inside.pages()[0] ?? await inside.newPage();
  const layers = () => page.evaluate(() => JSON.stringify([...document.querySelectorAll('canvas')].map(c => { const r = c.getBoundingClientRect(); return [c.id, c.width, c.height, r.x, r.y, r.width, r.height].map(n => typeof n === 'number' ? Math.round(n) : n).join(' '); })));
  await tab.goto('chrome://gpu').catch(e => say(e.message)), await wait(4000);
  say('gpu', (await tab.evaluate(() => { const all = n => (n.shadowRoot ? [...n.shadowRoot.childNodes].map(all).join(' ') : '') + (n.nodeType === 3 ? n.data : [...n.childNodes].map(all).join(' ')); return all(document.body).replace(/\s+/g, ' '); })).slice(0, 5000));
  const facts = () => tab.evaluate(() => {
    const get = k => { const c = document.createElement('canvas'); let why = ''; c.addEventListener('webglcontextcreationerror', e => { why = e.statusMessage; }); const g = c.getContext(k); return g ? g.getParameter(g.getExtension('WEBGL_debug_renderer_info')?.UNMASKED_RENDERER_WEBGL ?? g.RENDERER) : `none ${why}`; };
    let rtc;
    try { const c = new RTCPeerConnection(); rtc = String(c.createDataChannel('x').readyState); c.close(); } catch (e) { rtc = String(e); }
    return JSON.stringify({agent: navigator.userAgent, webgl: get('webgl'), experimental: get('experimental-webgl'), webgl2: get('webgl2'), rtc, isolated: crossOriginIsolated, dpr: devicePixelRatio, size: [innerWidth, innerHeight], touch: navigator.maxTouchPoints, coarse: matchMedia('(pointer: coarse)').matches});
  });
  tab.on('console', m => say('console', m.text().slice(0, 300)));
  tab.on('pageerror', e => say('error', String(e).slice(0, 300)));
  await inside.addInitScript(() => {
    const seen = window.__seen = {}, count = id => { seen[id] = (seen[id] ?? 0) + 1; };
    addEventListener('webglcontextlost', () => count('LOST'), true), addEventListener('webglcontextcreationerror', e => count(`NONE ${e.statusMessage}`), true);
    for (const T of [WebGLRenderingContext, WebGL2RenderingContext]) for (const k of Object.getOwnPropertyNames(T.prototype)) {
      const d = Object.getOwnPropertyDescriptor(T.prototype, k);
      if (typeof d.value !== 'function') continue;
      const full = /^(vertexAttrib(I|)Pointer|vertexAttribDivisor|enable|getExtension|texStorage|texImage|renderbufferStorage|pixelStorei|blendFunc|blendEquation|bufferData)/.test(k);
      T.prototype[k] = function (...a) {
        count(`${T.name.replace('RenderingContext', '')}.${k}${full ? ' ' + a.map(v => typeof v === 'object' && v ? v.constructor?.name : k === 'bufferData' && typeof v === 'number' && v > 65536 ? 'many' : v).join(',') : ''}`);
        return d.value.apply(this, a);
      };
    }
    const get = HTMLCanvasElement.prototype.getContext;
    HTMLCanvasElement.prototype.getContext = function (kind, how) { const c = get.call(this, kind, how); if (/webgl/.test(kind)) count(`getContext ${kind} ${JSON.stringify(how)} ${c ? 'is there' : 'is null'}`), c && (this.__gl = c); return c; };
    if (window.OffscreenCanvas) { const was = OffscreenCanvas.prototype.getContext; OffscreenCanvas.prototype.getContext = function (kind, how) { const c = was.call(this, kind, how); count(`offscreen getContext ${kind} ${c ? 'is there' : 'is null'}`); return c; }; }
  });
  inside.on('requestfailed', r => say('failed', new URL(r.url()).host, r.failure()?.errorText));
  for (const [name, url] of [['maps', 'https://www.google.com/maps/@40.744,-74.032,13z?hl=en']]) try {
    await tab.goto(url, {timeout: 60000, waitUntil: 'domcontentloaded'}).catch(e => say(name, e.message.slice(0, 200)));
    await wait(25000);
    say(name, 'at', tab.url().slice(0, 100), await facts());
    const seen = await tab.evaluate(() => window.__seen);
    for (const [k, n] of Object.entries(seen).sort()) say(name, 'call', n, k.slice(0, 200));
    say(name, 'canvases', await tab.evaluate(() => JSON.stringify([...document.querySelectorAll('canvas')].map(c => {
      const r = c.getBoundingClientRect(), s = getComputedStyle(c);
      return {id: c.id, size: [c.width, c.height], at: [r.x, r.y, r.width, r.height].map(Math.round), seen: [s.display, s.visibility, s.opacity], lost: c.__gl?.isContextLost(), error: c.__gl?.getError(), how: c.__gl?.getContextAttributes()};
    }))));
    say(name, 'layers', await layers());
    await picture(`${name}_seen`, page);
    await picture(`${name}_inside`, tab);
    await tab.mouse.move(300, 700), await tab.mouse.wheel(0, -600);
    await wait(8000);
    await picture(`${name}_nearer`, page);
  } catch (e) { say(name, String(e).slice(0, 400)); }
} catch (e) { say(String(e.stack).slice(0, 600)); }
await browser.close();
process.exit(0);
