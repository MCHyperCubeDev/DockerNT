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
    const seen = window.__seen = {};
    const plain = v => typeof v === 'object' && v ? `${v.constructor?.name} ${v.width ?? ''}x${v.height ?? ''} ${v.id ?? ''}` : typeof v === 'number' ? Math.round(v * 100) / 100 : String(v).slice(0, 40);
    for (const T of [CanvasRenderingContext2D, OffscreenCanvasRenderingContext2D, WebGLRenderingContext, WebGL2RenderingContext]) for (const k of Object.getOwnPropertyNames(T.prototype)) {
      const d = Object.getOwnPropertyDescriptor(T.prototype, k);
      if (typeof d.value !== 'function') continue;
      T.prototype[k] = function (...a) {
        const id = `${T.name.replace('RenderingContext', '')}.${k} on ${this.canvas?.id || '?'} ${this.canvas?.width}x${this.canvas?.height}`, s = seen[id] ??= {n: 0, last: []};
        ++s.n, s.last = [a.map(plain).join(', ') + (this.globalCompositeOperation ? ` (${this.globalCompositeOperation} ${this.globalAlpha} ${String(this.fillStyle).slice(0, 20)} ${this.filter})` : ''), ...s.last].slice(0, 2);
        return d.value.apply(this, a);
      };
    }
  });
  for (const [name, url] of [['ufo', 'https://testufo.com/'], ['minecraft', 'https://classic.minecraft.net/']]) try {
    await tab.goto(url, {timeout: 60000, waitUntil: 'domcontentloaded'}).catch(e => say(name, e.message.slice(0, 200)));
    await wait(15000);
    say(name, await facts());
    say(name, 'calls', JSON.stringify(await tab.evaluate(() => window.__seen)).slice(0, 9000));
    say(name, 'text', (await tab.evaluate(() => document.body.innerText)).replace(/\s+/g, ' ').slice(0, 1500));
    say(name, 'canvases', await tab.evaluate(() => JSON.stringify([...document.querySelectorAll('canvas')].map(c => {
      const r = c.getBoundingClientRect(), g = c.getContext('2d'), o = {id: c.id, size: [c.width, c.height], at: [r.x, r.y, r.width, r.height].map(Math.round), how: g?.getContextAttributes?.() ?? 'not 2d', style: c.style.cssText};
      if (g) { const colours = new Set(new Uint32Array(g.getImageData(0, 0, c.width, c.height).data.buffer)); o.colours = colours.size; }
      return o;
    }))));
    await tab.evaluate(() => document.querySelector('canvas')?.scrollIntoView({block: 'center'}));
    await wait(5000);
    say(name, 'layers', await layers());
    await picture(`${name}_seen`, page);
    await picture(`${name}_inside`, tab);
    say(name, 'scripts', await tab.evaluate(async () => {
      const found = [];
      for (const s of document.scripts) {
        const text = s.src ? await fetch(s.src).then(r => r.text(), () => '') : s.text;
        for (const m of text.matchAll(/RTCPeerConnection|desynchronized|UNABLE TO VSYNC|unable to VSYNC|WebGLRenderingContext/gi)) if (found.length < 24) found.push(`${s.src.split('/').at(-1)}: ${text.slice(Math.max(0, m.index - 250), m.index + 250)}`);
      }
      return JSON.stringify(found);
    }).catch(e => e.message));
  } catch (e) { say(name, String(e).slice(0, 400)); }
} catch (e) { say(String(e.stack).slice(0, 600)); }
await browser.close();
process.exit(0);
