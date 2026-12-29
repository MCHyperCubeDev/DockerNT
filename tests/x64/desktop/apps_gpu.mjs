// A program that draws with the browser's GPU and has windows in several tabs: one tab draws, the others get their pictures from it.
// In a real browser, whose GPU is SwiftShader (software), against apps_stand_in.py.
//   node tests/x64/desktop/apps_gpu.mjs [folder that has node_modules/playwright [folder for pictures]]
import {spawn} from 'node:child_process';
import {createRequire} from 'node:module';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url)), pictures = process.argv[3];
const {chromium} = createRequire(path.resolve(process.argv[2] ?? '.', 'x.js'))('playwright');
const name = `webnt-apps-gpu-${process.pid}`, port = 20000 + process.pid % 20000, url = `http://127.0.0.1:${port}/`;
let told = '';
const host = spawn('python3', [path.join(here, 'apps_stand_in.py'), name, 'gpu'], {stdio: ['ignore', 'pipe', 'inherit']});
host.stdout.on('data', d => told += d);
const gateway = spawn('python3', [path.join(here, '../../../web/desktop/gateway.py'), name, '--port', port],
                      {stdio: ['ignore', 'inherit', 'inherit'], env: {...process.env, WEBNT_PASSWORD: 'a password'}});
const browser = await chromium.launch({channel: process.env.CHROME_CHANNEL ?? 'chromium', args: [
  '--use-gl=angle', '--use-angle=swiftshader', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-features=Vulkan',
  '--enable-unsafe-webgpu', '--enable-unsafe-swiftshader', '--disable-dev-shm-usage']});
const log = [];
// What is seen, as the user sees it: of a page that is in front.
const seen = async (page, ...places) => {
  await page.bringToFront();
  const png = (await page.screenshot()).toString('base64');
  return page.evaluate(async ([png, places]) => {
    const image = new Image();
    image.src = 'data:image/png;base64,' + png;
    await image.decode();
    const c = new OffscreenCanvas(image.width, image.height).getContext('2d');
    c.drawImage(image, 0, 0);
    return places.map(([x, y]) => [...c.getImageData(x, y, 1, 1).data].slice(0, 3).join()).join(' ');
  }, [png, places]);
};
const left = [100, 200], right = [500, 200], red = '255,0,0', blue = '0,0,255', green = '0,255,0';
const until = async (what, test) => {
  let last;
  for (let i = 0; i < 100; ++i) {
    if ((last = await test()) === true) return console.log(`ok      ${what}`);
    await new Promise(r => setTimeout(r, 100));
  }
  throw new Error(`${what}: ${last}\nThe session was told:\n${told}\nThe pages said:\n${log.join('\n')}`);
};
const shows = (page, a, b) => async () => { const now = await seen(page, left, right); return now === `${a} ${b}` || now; };
try {
  await until('the gateway answers', () => fetch(url).then(r => r.ok, () => false));
  const context = await browser.newContext({viewport: {width: 700, height: 500}, locale: 'zh-CN'});
  context.on('page', p => {
    p.on('console', m => m.text().startsWith('Canvas2D') || log.push(m.text()));
    p.on('worker', w => w.on('console', m => log.push(`${w.url()}: ${m.text()}`)));
    p.on('pageerror', e => log.push(String(e)));
    p.on('crash', () => log.push(`crashed: ${p.url()}`));
  });
  // Chromium loses messages between tabs now and then: `lose` has the page do so with the next ones that it gets or sends.
  await context.addInitScript(() => {
    const p = BroadcastChannel.prototype, say = p.postMessage, hear = Object.getOwnPropertyDescriptor(p, 'onmessage');
    window.lose = {};
    const lost = kind => lose[kind] > 0 && lose[kind]--;
    p.postMessage = function(m) { if (!lost(m.seen ? 'seen' : m.show ? 'show' : 'other')) say.call(this, m); };
    Object.defineProperty(p, 'onmessage', {set(f) { hear.set.call(this, e => { if (!e.data.pixels || !lost('pixels')) f(e); }); }});
  });
  const list = await context.newPage();
  await list.goto(url);
  await list.fill('input[type=password]', 'a password');
  await list.keyboard.press('Enter');
  await list.waitForSelector('#screen');
  await list.goto(`${url}apps?gpu=any`);
  await list.waitForSelector('.grid a:has-text("Painter")');
  const click = async what => (await Promise.all([context.waitForEvent('page'), list.click(what)]))[0];
  const one = await click('.grid a:has-text("Painter")');
  await until('the tab draws what its program wants', shows(one, red, blue));
  const workers = page => page.workers().filter(w => w.url().includes('gpu.js')).length;
  const other = await one.title() === 'Painter 1' ? 'Painter 2' : 'Painter 1';
  await list.bringToFront();
  const two = context.pages().find(p => p !== one && p.url().includes('/app/')) ?? await click(`#windows li:has-text("${other}") a`);
  await until('another window of it is in another tab', shows(two, red, blue));
  if (workers(one) + workers(two) !== 1) throw new Error('both tabs draw');
  const [draws, gets] = workers(one) ? [one, two] : [two, one];
  if (pictures) await gets.screenshot({path: path.join(pictures, 'apps-gpu.png')});
  await gets.bringToFront();
  await gets.keyboard.press('F7');
  await until('what is new there is seen while the tab that draws is not', shows(gets, red, green));
  await until('and only there', shows(draws, red, blue));
  await draws.keyboard.press('F7');
  await until('the other way round, too', shows(draws, red, green));
  for (const kind of ['pixels', 'seen']) {
    await gets.evaluate(kind => { lose[kind] = 1; }, kind);
    await gets.keyboard.press('F8');
    await until(`a message is lost: ${kind}`, () => gets.evaluate(kind => lose[kind] === 0, kind));
    await until('what is new is seen all the same', shows(gets, red, blue));
    await gets.keyboard.press('F7');
    await until('and what is new after that', shows(gets, red, green));
  }
  await gets.setViewportSize({width: 640, height: 480});
  await until('a tab with another size', shows(gets, red, green));
  await gets.reload();
  await until('one that was loaded again', shows(gets, red, green));
  if (!await gets.evaluate(() => window.webntCard.programs)) throw new Error('the ball does not say that the GPU draws here');
  const before = told.match(/drawn by/g).length;
  await draws.close();
  await until('when the tab that draws is closed, the other one does it', shows(gets, red, blue));
  if (told.match(/drawn by/g).length !== before + 1 || workers(gets) !== 1) throw new Error('it is not drawn there');
  const back = await context.newPage();
  await back.addInitScript(() => { lose.show = 1; });  // it asks again
  await back.goto(`${url}app/${Number(new URL(gets.url()).pathname.split('/')[2]) === 101 ? 102 : 101}?gpu=any`);
  await until('and gives the first window its pictures', shows(back, red, blue));
  const desktop = await context.newPage();
  await desktop.goto(`${url}?gpu=any`);
  await until('on the desktop, the desktop draws', () => told.match(/drawn by/g).length === before + 2 && workers(desktop) === 1);
  const wrong = [...told.matchAll(/the GPU says: .*/g)].map(m => m[0]);
  if (wrong.length) throw new Error(wrong.join('\n'));
  console.log('PASS: the GPU of the browser, for programs in tabs');
} finally {
  await browser.close();
  host.kill();
  gateway.kill();
}
