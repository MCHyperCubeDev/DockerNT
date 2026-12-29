// Fingers on the desktop of a real Windows, as a phone's browser sends them: Notepad scrolls, Explorer scrolls and shows the menu
// of what is held, and Chrome (scripts/get_x64_chrome.sh) hears of every finger, scrolls and enlarges.
//   WEBNT_PASSWORD=... node tests/x64/desktop/touch_windows.mjs URL DIR SESSION [folder that has node_modules/playwright]
import {execFileSync} from 'node:child_process';
import {createServer} from 'node:http';
import {createRequire} from 'node:module';
import {writeFileSync, existsSync} from 'node:fs';
import path from 'node:path';

const [url, dir, session, tools = '.'] = process.argv.slice(2);
const {chromium} = createRequire(path.resolve(tools, 'x.js'))('playwright');
const run = (...program) => execFileSync('python3', ['-c', `import socket, sys
s = socket.socket(socket.AF_UNIX)
s.connect('\\0' + sys.argv[1])
s.sendall('\\t'.join(['r', *sys.argv[2:]]).encode() + b'\\n')`, session, ...program]);
// What Chrome in there says of its page.
let told = {};
const server = createServer((request, response) => {
  const at = new URL(request.url, 'http://x');
  if (at.pathname === '/told') told = JSON.parse(at.searchParams.get('all'));
  response.setHeader('content-type', 'text/html');
  response.end(`<!doctype html><meta name=viewport content="width=device-width"><title>Fingers</title>
<body style="margin:0;font:20px sans-serif">${Array.from({length: 300}, (_, i) => `<div style="height:40px;background:hsl(${i * 25},70%,80%)">Line ${i}</div>`).join('')}
<script>const all = {points: navigator.maxTouchPoints, coarse: matchMedia('(any-pointer: coarse)').matches, most: 0, types: {}, places: []};
let due;
const tell = () => { due ??= setTimeout(() => { due = null; all.y = Math.round(scrollY); all.scale = visualViewport.scale; fetch('/told?all=' + encodeURIComponent(JSON.stringify(all))); }, 100); };
for (const type of ['touchstart', 'touchmove', 'touchend', 'touchcancel', 'mousedown', 'click', 'contextmenu']) addEventListener(type, e => {
  all.types[type] = (all.types[type] ?? 0) + 1;
  if (e.touches) all.most = Math.max(all.most, e.touches.length);
  tell();
}, {passive: true, capture: true});
addEventListener('scroll', tell);
visualViewport.addEventListener('resize', tell);
tell();</script>`);
}).listen(8098, '127.0.0.1');

let failed = false;
const browser = await chromium.launch();
try {
  const context = await browser.newContext({viewport: {width: 1280, height: 800}, hasTouch: true});
  const page = await context.newPage();
  page.on('console', m => console.log(`[page] ${m.text()}`));
  await page.goto(url);
  await page.fill('input[type=password]', process.env.WEBNT_PASSWORD);
  await page.keyboard.press('Enter');
  await page.waitForSelector('#screen', {state: 'attached'});
  const wait = ms => page.waitForTimeout(ms);
  const picture = async name => {
    await page.screenshot({path: path.join(dir, 'out', `${name}.png`)});
    const small = await page.screenshot({type: 'jpeg', quality: 60});
    console.log(`[picture ${name}]\n${small.toString('base64').replace(/.{1,4000}/g, '$&\n')}[end of ${name}]`);
  };
  const check = (what, good, more = '') => {
    console.log(`${good ? 'ok  ' : 'FAIL'}    ${what}${more && ` (${more})`}`);
    failed ||= !good;
  };
  const until = async (test, seconds) => {
    for (let i = 0; i < seconds * 4; ++i, await wait(250)) if (await test()) return true;
    return false;
  };
  const phone = await context.newCDPSession(page);
  const touch = (type, ...points) => phone.send('Input.dispatchTouchEvent', {type, touchPoints: points.map(([x, y], id) => ({x, y, id, radiusX: 10, radiusY: 12, force: 0.5}))});
  // Along these ways, all fingers at once, in this many steps. It rests before it is let go, unless it is thrown.
  const swipe = async (ways, steps = 12, thrown = false) => {
    const at = i => ways.map(([x, y, tx, ty]) => [x + (tx - x) * i / steps, y + (ty - y) * i / steps]);
    await touch('touchStart', ...at(0));
    for (let i = 1; i <= steps; ++i) await touch('touchMove', ...at(i)), await wait(25);
    if (!thrown) await wait(300);
    await touch('touchEnd');
  };
  const tap = async (x, y, ms = 60) => {
    await touch('touchStart', [x, y]);
    await wait(ms);
    await touch('touchEnd');
  };
  // How many of the dots in a part of the screen are other ones than in a picture of before.
  const part = (x, y, w, h) => page.evaluate(([x, y, w, h]) => {
    const c = document.getElementById('screen'), k = c.width / c.getBoundingClientRect().width;
    return [...new Uint32Array(c.getContext('2d').getImageData(x * k, y * k, w * k, h * k).data.buffer)];
  }, [x, y, w, h]);
  const others = (a, b) => a.filter((v, i) => v !== b[i]).length / a.length;
  await wait(8000);

  writeFileSync(path.join(dir, 'rootfs/Users/Public/lines.txt'), Array.from({length: 400}, (_, i) => `Line ${i} ${'x'.repeat(i % 60)}`).join('\r\n'));
  run('notepad.exe', 'C:\\Users\\Public\\lines.txt');
  await wait(9000);
  // As large as the desktop, so that it is known where things are.
  const largest = async () => { await page.keyboard.down('Alt'); await page.keyboard.press('Space'); await page.keyboard.up('Alt'); await wait(700); await page.keyboard.press('x'); await wait(2000); };
  await largest();
  let before = await part(100, 200, 500, 300);
  await picture('touch_notepad');
  await swipe([[500, 500, 500, 250]]);
  await wait(1500);
  let after = await part(100, 200, 500, 300);
  await picture('touch_notepad_scrolled');
  check('Notepad scrolls', others(before, after) > 0.02, `${others(before, after).toFixed(3)} is new`);
  // Of the window that the fingers are on. The taskbar is in front of it in the list.
  const by_itself = () => page.evaluate(() => ahead.windows.find(({rect: [l, t, r, b]}) => 500 >= l && 500 < r && 400 >= t && 400 < b)?.own);
  check('it leaves that to Windows', await by_itself() === false);
  await swipe([[500, 500, 500, 250]], 5, true);
  await wait(1500);
  check('and rolls on', others(after, await part(100, 200, 500, 300)) > 0.02);
  await tap(1257, 12);  // closes it
  await wait(2000);

  run('explorer.exe', 'C:\\Windows\\System32');
  await wait(12000);
  await largest();
  await picture('touch_explorer');
  before = await part(400, 250, 500, 400);
  await swipe([[600, 600, 600, 300]]);
  await wait(2000);
  after = await part(400, 250, 500, 400);
  await picture('touch_explorer_scrolled');
  check('Explorer scrolls', others(before, after) > 0.08, `${others(before, after).toFixed(3)} is new`);
  await tap(420, 400, 900);
  await wait(2500);
  await picture('touch_explorer_menu');
  check('Explorer shows a menu where a finger is held', others(after, await part(400, 250, 500, 400)) > 0.05);
  await page.keyboard.press('Escape');
  await wait(500);
  await tap(1257, 12);
  await wait(1500);

  if (existsSync(path.join(dir, 'rootfs/Program Files/Google/Chrome/Application/chrome.exe'))) {
    run('C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe', '--no-first-run', '--no-default-browser-check', '--start-maximized', '--user-data-dir=C:\\Users\\Public\\touch', 'http://127.0.0.1:8098/');
    check('Chrome opens the page', await until(() => told.points !== undefined, 90));
    await wait(6000);
    await picture('touch_chrome');
    const fingers = await page.evaluate(() => navigator.maxTouchPoints);  // this browser's own, which is 1 here
    check('Chrome knows of the touch screen', told.points === fingers && told.coarse, JSON.stringify(told));
    await swipe([[600, 600, 600, 300]]);
    check('Chrome scrolls', await until(() => told.y > 100, 10), JSON.stringify(told));
    await swipe([[560, 400, 400, 400], [640, 400, 800, 400]]);
    check('and does so by itself', await until(by_itself, 5), JSON.stringify(await page.evaluate(() => ahead.windows.map(w => [...w.rect, w.own]))));
    check('Chrome hears of two fingers', await until(() => told.most === 2, 10));
    check('and enlarges the page', await until(() => told.scale > 1.3, 5), JSON.stringify(told));
    await picture('touch_chrome_larger');
    await swipe([[300, 400, 550, 400], [900, 400, 650, 400]]);
    await swipe([[200, 300, 210, 320], [350, 300, 360, 320], [500, 300, 510, 320], [650, 300, 660, 320], [800, 300, 810, 320]]);
    check('and of five', await until(() => told.most === 5, 10), JSON.stringify(told));
    await tap(600, 400);
    check('a tap is a click', await until(() => told.types?.click >= 1, 10), JSON.stringify(told));
    await tap(1257, 12);
  }
} finally {
  await browser.close();
  server.close();
}
process.exit(failed ? 1 : 0);
