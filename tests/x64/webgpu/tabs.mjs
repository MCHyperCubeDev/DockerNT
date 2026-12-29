// Edge and Chrome with each window in a tab of the browser (web/desktop/apps.py), drawn by its GPU: one tab draws for all of a
// program's. The GPU is SwiftShader here: software.
//   DIR=(the installed Windows) node tabs.mjs ADDRESS COOKIE       started in the folder that has node_modules/playwright
import {execFileSync, spawn} from 'node:child_process';
import {createRequire} from 'node:module';
import fs from 'node:fs';
import path from 'node:path';

const dir = process.env.DIR, pages = path.join(dir, 'out/tab-pages'), [address, cookie] = process.argv.slice(2);
const {chromium} = createRequire(path.join(process.cwd(), 'x.js'))('playwright');
let failed = 0;
const result = (good, what) => { console.log(`${good ? 'PASS' : 'FAIL'}  ${what}`); if (!good) failed = 1; return good; };
const wait = ms => new Promise(r => setTimeout(r, ms));
fs.mkdirSync(pages, {recursive: true});
const article = (title, color) => `<!doctype html><title>${title}</title><body style="font:20px/1.6 Georgia,serif;margin:0 2em;background:${color}"><b style="position:fixed;top:8px;left:950px">0</b><h1>${title}</h1>` +
  Array.from({length: 80}, (_, i) => `<h2>Part ${i + 1}</h2><p>${'Each window of a program is in a tab of its own, and one of them draws for all. '.repeat(6)}</p>`).join('') +
  '<script>const n = document.querySelector("b"); setInterval(() => { ++n.textContent; }, 200)</script>';  // something always moves
fs.writeFileSync(path.join(pages, 'one.html'), article('First article', '#c0ffc0'));
fs.writeFileSync(path.join(pages, 'two.html'), article('Second article', '#c0c0ff'));
const server = spawn('python3', ['-m', 'http.server', '8098', '--bind', '127.0.0.1', '--directory', pages], {stdio: 'ignore'});
// As the gateway's --run does it: a line to the session.
const run = line => execFileSync('python3', ['-c', 'import socket, sys; s = socket.socket(socket.AF_UNIX); s.connect("\\0test"); s.sendall(sys.argv[1].encode() + b"\\n"); s.close()', `r\t${line}`]);
const browser = await chromium.launch({channel: 'chromium', args: [
  '--use-gl=angle', '--use-angle=swiftshader', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-features=Vulkan',
  '--enable-unsafe-webgpu', '--enable-unsafe-swiftshader', '--disable-dev-shm-usage']});
const picture = async (page, name) => {
  const jpeg = await page.screenshot({type: 'jpeg', quality: 60});
  console.log(`[picture ${name}]\n${jpeg.toString('base64').replace(/.{4000}/g, '$&\n')}\n[end of ${name}]`);
};
// How much of the page has the article's colour.
const share = async (page, [r, g, b], clip) => {
  const d = execFileSync('ffmpeg', ['-loglevel', 'error', '-i', '-', '-pix_fmt', 'rgb24', '-f', 'rawvideo', '-'], {input: await page.screenshot({clip}), maxBuffer: 1 << 26});
  let n = 0;
  for (let i = 0; i < d.length; i += 3) n += Math.abs(d[i] - r) + Math.abs(d[i + 1] - g) + Math.abs(d[i + 2] - b) < 24;
  return n * 3 / d.length;
};
const kGreen = [0xc0, 0xff, 0xc0], kBlue = [0xc0, 0xc0, 0xff];
// What the worker that draws knows of the other tabs (gpu.js), and what these have got and answered.
const inside = async tabs => {
  const all = [];
  for (const t of tabs) for (const w of t.workers().filter(w => w.url().includes('gpu.js'))) {
    await w.evaluate(() => { const f = Gpu.prototype.send_soon; Gpu.prototype.send_soon = function() { self.drawing = this; return f.call(this); }; });
    await wait(1000);
    all.push(await w.evaluate(() => self.drawing ? {serial: drawing.serial, asked: drawing.asked.length, first: drawing.asked[0], sending: drawing.sending,
      surfaces: [...drawing.surfaces.keys()], tabs: [...drawing.tabs].map(([n, t]) => [n, t.rests]), afar: [...drawing.afar.values()], unanswered: [...drawing.unanswered],
      kept: [...drawing.kept].map(([n, k]) => [n, k.heard, ...k.map(p => p.serial)])} : 'nothing is new'));
  }
  for (const t of tabs) all.push(await t.evaluate(() => ({hidden: document.hidden, layers: document.querySelectorAll('#behind canvas').length, ...window.between})));
  return all.map(a => JSON.stringify(a)).join('\n    ');
};
const canvases = page => page.evaluate(() => document.querySelectorAll('#behind canvas').length);
const draws = page => page.workers().filter(w => w.url().includes('gpu.js')).length;
const until = async (what, page, test, seconds = 60) => {
  const began = Date.now();
  while (Date.now() - began < seconds * 1000) {
    if (await test()) return result(true, `${what}, after ${((Date.now() - began) / 1000).toFixed(1)} s`);
    await wait(500);
  }
  await picture(page, `tabs-failed-${Date.now() % 1000}`);
  return result(false, what);
};
// It is scrolled for some seconds: the pictures that the GPU has drawn in each, as the page counts them.
const scroll = async page => {
  await page.bringToFront();
  await page.mouse.move(500, 400);
  await page.evaluate(() => { window.pictures = []; addEventListener('webnt-fps', ({detail}) => window.pictures.push(detail)); });
  for (let i = 0; i < 40; ++i) await page.mouse.wheel(0, 100), await wait(120);
  return (await page.evaluate(() => window.pictures)).join(' ');
};
try {
  const context = await browser.newContext({viewport: {width: 1280, height: 800}});
  await context.addCookies([{name: 'webnt', value: cookie, url: address}]);
  // What the kernel says: which surfaces are in a tab, and how many pictures each has got.
  const surfaces = new Map(), news = new Map();
  context.on('page', p => {
    p.on('websocket', s => s.on('framereceived', ({payload}) => {
      if (typeof payload !== 'string') return;
      const n = payload.split(' ');
      if (n[0] === 'k') news.set(`${n[1]} ${n[2]}`, (news.get(`${n[1]} ${n[2]}`) ?? 0) + 1);
      if (n[0] === 'b') surfaces.set(p, n.slice(2).flatMap((_, i, all) => i % 16 ? [] : [`${all[i]} ${all[i + 1]}`]));
    }));
    p.on('pageerror', e => console.log(`[page] ${e}`));
    p.on('crash', () => result(false, `a tab crashed: ${p.url()}`));
  });
  await context.addInitScript(() => {
    const p = BroadcastChannel.prototype, say = p.postMessage, hear = Object.getOwnPropertyDescriptor(p, 'onmessage');
    window.between = {got: 0, answered: 0, said: []};
    p.postMessage = function(m) { m.seen ? ++between.answered : between.said = [...between.said, m].slice(-6); return say.call(this, m); };
    Object.defineProperty(p, 'onmessage', {set(f) { hear.set.call(this, e => { if (e.data.pixels) ++between.got, between.last = e.data.show; f(e); }); }});
  });
  const list = await context.newPage();
  await list.goto(`${address}apps?gpu=any`);
  await list.waitForSelector('.grid a:has-text("Command Prompt")', {timeout: 90000});
  for (const [name, program] of Object.entries({
    Edge: 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe',
    Chrome: 'C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe',
  })) {
    const open = async file => {
      const page = context.waitForEvent('page', {timeout: 120000});
      run([program, '--no-first-run', '--no-default-browser-check', `--user-data-dir=C:\\Users\\Public\\${name}tabs`, '--new-window', `http://127.0.0.1:8098/${file}`].join('\t'));
      return page;
    };
    // Some tab has to be there before the program looks for a GPU. That is the one that draws.
    await list.bringToFront();
    const [prompt] = await Promise.all([context.waitForEvent('page'), list.locator('.grid a', {hasText: 'Command Prompt'}).first().click()]);
    await until('a console has a tab', prompt, () => prompt.evaluate(() => Number(document.documentElement.dataset.pictures) > 0), 90);
    let one, two;
    try {
      one = await open('one.html');
      if (!await until(`${name} is drawn by the GPU in its tab`, one, async () => await canvases(one) > 0 && await share(one, kGreen) > 0.4, 120)) continue;
      await wait(2000);
      await picture(one, `${name}-tab`);
      result(await share(one, kGreen, {x: 100, y: 780, width: 900, height: 20}) > 0.5, `${name} fills its tab, to the bottom`);
      console.log(`${name}, scrolled: ${await scroll(one)} pictures a second`);
      two = await open('two.html');
    } catch (e) {
      result(false, `${name}: ${e.message}`);
      continue;
    }
    await two.bringToFront();
    if (!await until(`another window of ${name} is in another tab`, two, async () => await canvases(two) > 0 && await share(two, kBlue) > 0.4, 90)) continue;
    const tabs = [prompt, one, two];
    result(tabs.reduce((n, t) => n + draws(t), 0) === 1, `one tab draws for ${name}: ${tabs.map(draws).join(' ')}`);
    const host = tabs.find(draws), text = {x: 0, y: 200, width: 900, height: 500}, before = await two.screenshot({clip: text});
    console.log(`${name}, scrolled in the ${draws(two) ? 'tab that draws' : 'other tab'}: ${await scroll(two)} pictures a second`);
    result(!before.equals(await two.screenshot({clip: text})) && await share(two, kBlue) > 0.4, `${name} scrolls there`);
    await picture(two, `${name}-second-tab`);
    // The wheel turns what the mouse is over, also when the user was in another tab until then.
    const still = await one.screenshot({clip: text});
    await two.mouse.move(700, 15);
    await one.mouse.move(500, 400);
    for (let i = 0; i < 5; ++i) await one.mouse.wheel(0, 100), await wait(120);
    await until(`the first window of ${name} scrolls while the user was in the other`, one, async () => !still.equals(await one.screenshot({clip: text})), 5);
    const turn = async (what, page, before) => {
      const was = await page.screenshot({clip: text});
      await before();
      for (let i = 0; i < 5; ++i) await page.mouse.wheel(0, 100), await wait(120);
      await wait(1000);
      console.log(`[try] ${what}: ${was.equals(await page.screenshot({clip: text})) ? 'still' : 'scrolls'}`);
    };
    await turn('again', one, async () => {});
    await turn('moved', one, () => one.mouse.move(510, 410));
    await turn('in front of the browser', one, () => one.bringToFront());
    await turn('clicked', one, () => one.mouse.click(500, 400));
    await turn('the other, moved', two, () => two.mouse.move(520, 420));
    await turn('the other, clicked', two, () => two.mouse.click(500, 400));
    await turn('the first, clicked again', one, () => one.mouse.click(500, 400));
    // As when the tabs are on two screens: the program must not think that one window covers the other.
    await one.evaluate(() => { window.pictures = []; addEventListener('webnt-fps', ({detail}) => window.pictures.push(detail)); });
    await two.mouse.click(500, 400);
    news.clear();
    await wait(6000);
    console.log(`meanwhile, by surface: ${JSON.stringify([...news])}; the first window has ${surfaces.get(one)}, the other ${surfaces.get(two)}`);
    const behind = (await one.evaluate(() => window.pictures)).slice(2);
    if (!result(behind.filter(n => n > 0).length * 2 > behind.length, `what moves in the first window of ${name} goes on while the user is in the other: ${behind.join(' ')} pictures a second`))
      console.log(`the tabs:\n    ${await inside(tabs)}`);
    await one.bringToFront();
    await until(`the first window of ${name} is still there`, one, async () => await share(one, kGreen) > 0.4, 15);
    if (host) {
      await host.close();
      // The one that the user was in last goes on drawing.
      const left = [one, two].filter(t => t !== host);
      await until(`another tab draws for ${name} when the one that did is closed`, left[0], async () => left.some(draws), 60);
      const other = left.find(draws) ?? left[0], color = other === two ? kBlue : kGreen, third = left.find(t => t !== other);
      await other.bringToFront();
      await other.mouse.click(500, 400);
      await until(`${name} is seen there, with its text`, other, async () => await canvases(other) > 0 && await share(other, color) > 0.4 && await share(other, [0, 0, 0], text) > 0.001, 60);
      await picture(other, `${name}-after`);
      if (third) {
        await third.bringToFront();
        await third.mouse.click(500, 400);
        await until(`${name}'s other window gets its pictures from there`, third, async () => !draws(third) && await canvases(third) > 0 && await share(third, third === two ? kBlue : kGreen) > 0.4 && await share(third, [0, 0, 0], text) > 0.001, 30);
        await picture(third, `${name}-after-other`);
      }
    }
    run(`taskkill.exe\t/f\t/im\t${path.win32.basename(program)}`);
    await wait(3000);
    for (const t of [prompt, one, two]) if (!t.isClosed()) await t.close();
  }
} catch (e) {
  result(false, e.stack);
} finally {
  await browser.close();
  server.kill();
}
process.exit(failed);
