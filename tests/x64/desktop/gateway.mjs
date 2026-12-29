// The gateway and its page in a real browser, against stand_in.py: who gets in, the pixels, the sound, the mouse and the keyboard.
//   node tests/x64/desktop/gateway.mjs [folder that has node_modules/playwright]
import {spawn} from 'node:child_process';
import {createRequire} from 'node:module';
import {strict as assert} from 'node:assert';
import {existsSync} from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {ears, hear} from './listen.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const {chromium} = createRequire(path.resolve(process.argv[2] ?? '.', 'x.js'))('playwright');
const name = `webnt-test-${process.pid}`, port = 20000 + process.pid % 20000, url = `http://127.0.0.1:${port}/`;
const packed = process.env.WEBNT_PICTURES !== '0' && existsSync(path.join(here, '../../../build/linux-x64/pntpicture'));
let told = '';
const until = async (what, test) => {
  for (let i = 0; i < 100; ++i) {
    if (await test()) return console.log(`ok      ${what}`);
    await new Promise(r => setTimeout(r, 100));
  }
  throw new Error(`${what}; the session was told:\n${told}`);
};

const host = spawn('python3', [path.join(here, 'stand_in.py'), name], {stdio: ['ignore', 'pipe', 'inherit']});
host.stdout.on('data', d => told += d);
const serve = () => spawn('python3', [path.join(here, '../../../web/desktop/gateway.py'), name, '--port', port],
                          {stdio: ['ignore', 'inherit', 'inherit'], env: {...process.env, WEBNT_UDP: '0', WEBNT_PASSWORD: 'right & proper', WEBNT_COOKIE: 'for this test'}});
let gateway = serve();
const browser = await chromium.launch();
try {
  await until('the gateway answers', () => fetch(url).then(r => r.ok, () => false));
  const old = Math.floor(Date.now() / 1000) - 60;
  for (const what of ['desktop.js', 'sound.js', 'voice.js', 'gpu.js', 'session', 'sound', 'gpu/1', 'state', 'no-such-page'])
    for (const cookie of ['', 'webnt=', `webnt=${old}.0`, 'webnt=99999999999.0'])
      assert.equal((await fetch(url + what, {headers: {cookie}})).status, 401, what);
  console.log('ok      nothing without the password');

  const context = await browser.newContext({viewport: {width: 640, height: 480}});
  await ears(context);
  await context.addInitScript(() => addEventListener('DOMContentLoaded', () => document.head.append(Object.assign(document.createElement('style'), {textContent: '#bar { display: none }'}))));  // the desktop alone: the taskbar has taskbar.mjs
  const page = await context.newPage(), sockets = [], scripts = [];
  context.on('request', r => { if (/\.(js|css)(\?|$)/.test(r.url())) scripts.push(r.url()); });
  page.on('websocket', s => { if (s.url().endsWith('/session')) sockets.push(s); });
  page.on('pageerror', e => { throw e; });
  await page.goto(url);
  // Ctrl and the wheel never zoom a page, wherever the mouse is: the browser is told so in time.
  const zooms = async (x, y) => {
    await page.evaluate(() => addEventListener('wheel', event => { window.zoomed = event.ctrlKey && !event.defaultPrevented; }, {once: true}));
    await page.mouse.move(x, y);
    await page.keyboard.down('Control');
    await page.mouse.wheel(0, 100);
    await page.waitForFunction(() => 'zoomed' in window);
    await page.keyboard.up('Control');
    return page.evaluate(() => { const was = window.zoomed; delete window.zoomed; return was; });
  };
  assert.equal(await zooms(5, 5), false, 'the page of the password zooms');
  await page.fill('input[type=password]', 'wrong');
  await page.keyboard.press('Enter');
  await page.waitForSelector('text=not the password');
  await page.fill('input[type=password]', 'right & proper');
  await page.keyboard.press('Enter');
  const pixel = (x, y) => page.evaluate(([x, y]) => [...document.getElementById('screen').getContext('2d').getImageData(x, y, 1, 1).data], [x, y]);
  await until('the picture, with its colours', async () => String(await pixel(300, 200).catch(() => '')) === '32,64,96,255');
  await until('the size of the page', () => told.includes('z 640 480 96\n'));
  await until('the pointer', () => page.evaluate(() => document.getElementById('screen').style.cursor === 'text'));

  await page.mouse.move(100, 50);
  await page.mouse.down();
  await until('a part that changed', async () => String(await pixel(100, 50)) === '255,128,0,255');
  assert.equal(String(await pixel(89, 50)), '32,64,96,255');
  await page.mouse.up();
  await until('the mouse', () => told.replace(/^S\n/gm, '').includes('m 100 50 0\nm 100 50 1\nm 100 50 0\n'));  // S, the sound, comes by another way
  const near = (a, b) => Math.abs(a - b) < 10;
  await until('the sound, left and right, without a gap', async () => {
    const [left, right] = await hear(page);
    return near(left?.pitch, 1000) && near(right?.pitch, 3000) && Math.abs(left.loud - 8000 / 32768) < 0.01 && left.silence < 3 && right.silence < 3;
  });
  await page.mouse.wheel(0, 100);
  await until('the wheel', () => told.includes('w -120\n'));
  assert.equal(await zooms(100, 50), false, 'the desktop zooms');
  await until('Ctrl and the wheel, for the program', () => told.includes('k 162 1\nw -120\nk 162 0\n'));
  await page.evaluate(() => document.body.append(Object.assign(document.createElement('div'), {id: 'over', style: 'position: fixed; inset: 0; z-index: 9999'})));
  assert.equal(await zooms(100, 50), false, 'what is over the desktop zooms');  // as the taskbar and the ball are
  await page.evaluate(() => document.getElementById('over').remove());
  await page.keyboard.press('Shift+A');
  await until('keys', () => told.includes('k 160 1\nk 65 1\nk 65 0\nk 160 0\n'));
  await page.keyboard.insertText('记事本');
  await until('text of an input method', () => told.includes('t 记事本\n'));

  // Two fingers, each by itself; what moves in the same moment is one line. No finger is a mouse.
  const hand = await context.newCDPSession(page), untouched = told.length;
  const fingers = (type, ...points) => hand.send('Input.dispatchTouchEvent', {type, touchPoints: points.map(([id, x, y]) => ({id, x, y, radiusX: 5, radiusY: 6, force: 0.5}))});
  await fingers('touchStart', [1, 100, 100]);
  await fingers('touchStart', [1, 100, 100], [2, 200, 100]);
  await fingers('touchMove', [1, 90, 110], [2, 210, 110]);
  await page.waitForTimeout(100);
  await fingers('touchEnd', [2, 210, 110]);
  await fingers('touchCancel');
  const lines = () => told.slice(untouched).split('\n').filter(l => /^[Fm]/.test(l)).map(l => l.replace(/^F \d+/, 'F'));
  await until('fingers', () => lines().length >= 5);
  assert.deepEqual(lines(), ['F 0 100 100 1 10 12 512', 'F 1 200 100 1 10 12 512', 'F 0 90 110 2 10 12 512 1 210 110 2 10 12 512',
                             'F 1 210 110 3 1 1 0', 'F 0 90 110 4 10 12 0']);

  const mixed = page.evaluate(async () => {
    const canvas = document.getElementById('screen'), paint = canvas.getContext('2d');
    const seen = new Set();
    let mixed = 0;
    for (const end = performance.now() + 2500; performance.now() < end; await new Promise(requestAnimationFrame)) {
      const colours = new Set([5, 125, 245, 365, 475].map(y => String(paint.getImageData(300, y, 1, 1).data)));
      if (colours.size > 1) ++mixed;
      for (const c of colours) seen.add(c);
    }
    return [mixed, seen.size];
  });
  await page.keyboard.press('F9');
  const [torn, colours] = await mixed;
  assert.ok(colours >= 3, `${colours} colours came`);
  assert.equal(torn, 0, 'a picture was shown that was not whole');
  console.log('ok      only whole pictures, while all of it changes all the time');

  // Scrolled up and down: every pixel is what it was made to be, whether it was sent, or moved by the page itself.
  let bytes = 0;
  sockets.forEach(s => s.on('framereceived', ({payload}) => { if (typeof payload !== 'string' && payload.readUInt16LE(4)) bytes += payload.length; }));
  const wrong = (by, on = page) => on.evaluate(by => {
    const d = document.getElementById('screen').getContext('2d').getImageData(0, 0, 640, 480).data;
    let wrong = 0;
    for (let y = 40; y < 440; ++y) for (let x = 0; x < 640; ++x) {
      const n = y + by, m = n % 300, i = (y * 640 + x) * 4;
      let p = ((x >> 3) + n) % 5 ? 0xF0F0F0 : Number(BigInt(n) * 2654435761n >> 8n & 0xFFFFFFn), a = 255;
      if (m >= 100 && m < 200 && x >= 200 && x < 400) p = (x + n) % 256 << 16 | (x * 3 + n) % 256 << 8 | (x + n * 5) % 256;
      if (m >= 220 && m < 240 && x >= 450 && x < 500) [p, a] = x % 2 ? [(x - 450) << 8 | n % 128, 127] : [0, 0];
      // What can be seen through is kept multiplied, so not every colour comes back.
      const near = (shown, should) => a === 255 ? shown === should : Math.abs(shown * a / 255 - should) <= 1.5;
      if (d[i + 3] !== a || a && !(near(d[i], p >> 16) && near(d[i + 1], p >> 8 & 255) && near(d[i + 2], p & 255))) ++wrong;
    }
    return wrong;
  }, by);
  const sizes = [];
  for (const by of [0, 30, 60, 330, 300, 201, 1000, 999]) {
    bytes = 0;
    await page.keyboard.insertText(`page ${by}`);
    await until(`the page at ${by}`, async () => await wrong(by) === 0);
    sizes.push(bytes);
  }
  if (packed) assert.ok(sizes[1] < sizes[0] / 3 && sizes[7] < sizes[0] / 5, `scrolling costs less than the page: ${sizes}`);
  console.log(`ok      scrolling, in bytes: ${sizes}`);
  assert.equal(await page.evaluate(() => document.documentElement.dataset.bypixels), undefined, 'this browser paints as it should');
  // What was there for a while and comes again is not sent again.
  sizes.length = 0;
  for (const by of [999, 5000, 999, 5000]) {
    await page.waitForTimeout(900);
    bytes = 0;
    await page.keyboard.insertText(`page ${by}`);
    await until(`the page at ${by} again`, async () => await wrong(by) === 0);
    sizes.push(bytes);
  }
  if (packed) assert.ok(sizes[1] > 50000 && sizes[2] < 3000 && sizes[3] < 3000, `what was there before costs nothing: ${sizes}`);
  console.log(`ok      what was there before, in bytes: ${sizes}`);

  // The desktop begins anew while a picture is on the way: nothing that was there before comes back empty.
  for (let late = 0; late < 12; ++late) {
    const by = 7000 + late * 1000;
    await page.keyboard.insertText(`page ${by}`);
    await until(`the page while it begins anew (${late} ms)`, async () => await wrong(by) === 0);
    await page.waitForTimeout(800);
    await page.keyboard.insertText(`during ${late} ${by + 500}`);
    await page.waitForTimeout(300);
    await until(`the page while it begins anew (${late} ms)`, async () => await wrong(by + 500) === 0);
    await page.keyboard.insertText(`page ${by}`);
    await page.waitForTimeout(300);
    assert.equal(await wrong(by), 0, `pixels that are wrong after the desktop began anew ${late} ms after a picture`);
  }
  console.log('ok      what was there before, after the desktop began anew');
  await page.evaluate(() => { const c = document.getElementById('screen'); c.getContext('2d').clearRect(0, 0, 640, 480); c.dispatchEvent(new Event('contextrestored')); });
  await until('all of it again when the page has lost it', async () => await wrong(18000) === 0);

  // A window that is dragged is where the pointer is at once, though the session never says where it goes; and at no moment
  // is it missing or there twice.
  const green_in = async page => {  // how much is green
    const shot = await page.screenshot({type: 'png'});
    return await page.evaluate(async data => {
      const image = await createImageBitmap(new Blob([Uint8Array.from(atob(data), c => c.charCodeAt(0))]));
      const paint = new OffscreenCanvas(image.width, image.height).getContext('2d');
      paint.drawImage(image, 0, 0);
      const d = paint.getImageData(0, 0, image.width, image.height).data;
      let n = 0;
      for (let i = 0; i < d.length; i += 4) if (d[i] < 9 && d[i + 1] > 180 && d[i + 2] < 9) ++n;
      return n;
    }, shot.toString('base64'));
  };
  await page.keyboard.press('F7');
  const seen = async () => {  // what is red in the page as it is shown: left, top, right, bottom and how much of that is red
    const shot = await page.screenshot({type: 'png'});
    return await page.evaluate(async data => {
      const image = new Image();
      image.src = data;
      await image.decode();
      const c = new OffscreenCanvas(image.width, image.height), paint = c.getContext('2d');
      paint.drawImage(image, 0, 0);
      const d = paint.getImageData(0, 0, c.width, c.height).data;
      let l = 1e9, t = 1e9, r = 0, b = 0, n = 0;
      for (let i = 0; i < d.length; i += 4) if (d[i] > 180 && d[i + 1] < 9 && d[i + 2] < 9) {
        const x = i / 4 % c.width, y = Math.floor(i / 4 / c.width);
        l = Math.min(l, x), t = Math.min(t, y), r = Math.max(r, x + 1), b = Math.max(b, y + 1), ++n;
      }
      return [l, t, r, b, n].join(' ');
    }, `data:image/png;base64,${shot.toString('base64')}`);
  };
  await until('a window', async () => await seen() === '150 181 250 260 7900');
  await page.mouse.move(200, 200);
  await page.mouse.down();
  const apart = () => page.evaluate(() => document.querySelectorAll('#lift canvas').length);
  while (!await apart()) assert.equal(await seen(), '150 181 250 260 7900');
  assert.equal(await seen(), '150 181 250 260 7900');
  for (const [x, y] of [[230, 210], [10, 100], [560, 60], [500, 400]]) {
    await page.mouse.move(x, y);
    const [l, t] = [Math.max(0, x - 50), Math.max(0, y - 20) + 1], bottom = Math.min(440, Math.max(0, y - 20) + 80);
    assert.equal(await seen(), `${l} ${t} ${x + 50} ${bottom} ${(x + 50 - l) * (bottom - t)}`, 'where the pointer took it');
  }
  await page.mouse.move(400, 300);
  await page.mouse.up();
  await page.mouse.move(410, 310);
  while (await apart()) assert.equal(await seen(), '350 281 450 360 7900');
  assert.equal(await seen(), '350 281 450 360 7900');
  console.log('ok      a window that is dragged follows the pointer without the session, behind what is in front of it');

  // The same where the session says nothing for half a second: the page does not wait for it, and knows what was behind.
  await page.keyboard.insertText('windows');
  await until('two windows', async () => await seen() === '150 180 250 260 8000');
  // A program puts another surface where one was: the same canvas shows it, so that nothing is empty until the worker has it.
  const said = await page.evaluate(() => {
    const said = [], before = onDesktop, at = (surface, l, t, r, b) => [99, surface, 0, 256, 0, 0, r - l, b - t, l, t, r - l, b - t, l, t, r, b];
    gpus.set(99, {postMessage: ({show, surface, hide, canvas}) => said.push(hide ? `hide ${hide}` : `${show}: ${surface}${canvas ? ' new' : ''}`)});
    const steps = [[at(1, 10, 10, 50, 40), at(2, 0, 0, 100, 90)], [at(1, 10, 10, 50, 40), at(3, 0, 0, 100, 90)], [at(3, 0, 0, 100, 90), at(4, 0, 0, 100, 90)], []];
    for (const step of steps) onDesktop = step.flat(), arrange(), said.push('|');
    onDesktop = before, gpus.delete(99), arrange();
    return said.join(', ').replace(/99 (\d+)/g, (_, n) => 'abcd'[n - 1]);
  });
  assert.equal(said, 'a: 1 new, b: 2 new, |, b: 3, |, c: 4 new, hide a, |, hide b, hide c, |');
  console.log('ok      a canvas for each place, whatever surface is there');

  const guessed = () => page.evaluate(() => document.querySelectorAll('#ahead canvas').length);
  const before = await green_in(page);
  await page.mouse.move(200, 190);
  await page.mouse.down();
  assert.equal(await guessed(), 0, 'a press alone moves nothing');
  for (const [x, y] of [[230, 210], [450, 330]]) {
    await page.mouse.move(x, y);
    assert.equal(await seen(), `${x - 50} ${y - 10} ${x + 50} ${y + 70} 8000`, 'at once');
  }
  assert.equal(await green_in(page), before + 100 * 80, 'what was behind it');
  await page.mouse.up();
  assert.equal(await guessed(), 1);
  while (await guessed()) assert.equal(await seen(), '400 320 500 400 8000');
  assert.equal(await seen(), '400 320 500 400 8000');
  assert.equal(await page.evaluate(() => document.getElementById('screen').style.mask), '');
  // Nor does it go back when all that the server says comes seconds late, though the line was quick before.
  await page.mouse.move(450, 330);
  await page.mouse.down();
  await page.mouse.move(350, 230);
  await page.mouse.up();
  await page.evaluate(() => { last = last.then(() => new Promise(done => setTimeout(done, 4000))); });
  const let_go = Date.now();
  while (await guessed()) assert.equal(await seen(), '300 220 400 300 8000', 'it stays where it was let go');
  assert.equal(await seen(), '300 220 400 300 8000');
  assert.ok(Date.now() - let_go > 3500);
  await page.mouse.move(350, 230);
  await page.mouse.down();
  await page.mouse.move(450, 330);
  await page.mouse.up();
  await until('back again', async () => !await guessed() && await seen() === '400 320 500 400 8000');
  // One that the server does not move goes back.
  await page.evaluate(() => { const now = socket.send.bind(socket); socket.send = line => { if (!line.startsWith('m ')) now(line); }; });
  await page.mouse.move(450, 330);
  await page.mouse.down();
  await page.mouse.move(460, 230);
  assert.equal(await seen(), '410 220 510 300 8000');
  await until('a guess that was wrong is taken back', async () => await seen() === '400 320 500 400 8000');
  await page.mouse.up();
  await page.evaluate(() => { delete socket.send; });
  // A window that is behind another one comes to the front.
  await page.mouse.move(450, 330);
  await page.mouse.down();
  await page.mouse.move(250, 150);
  await page.mouse.up();
  await until('the session has done it', async () => !await guessed() && await seen() === '200 140 300 220 8000');
  await page.mouse.move(120, 280);
  await page.mouse.down();
  await page.mouse.up();
  assert.equal(await green_in(page), 300 * 200, 'in front at once');
  assert.equal(await guessed(), 1);
  while (await guessed()) assert.equal(await green_in(page), 300 * 200);
  assert.equal(await green_in(page), 300 * 200);
  // One that was put away is there again as it was, when its button is pressed.
  const button = async x => {
    await page.mouse.move(x, 460);
    await page.mouse.down();
    await page.mouse.up();
  };
  await button(150);
  await until('a window is put away', async () => await green_in(page) === 0);
  await button(150);
  assert.equal(await green_in(page), 300 * 200, 'it comes back at once');
  assert.equal(await guessed(), 1);
  while (await guessed()) assert.equal(await green_in(page), 300 * 200);
  assert.equal(await green_in(page), 300 * 200);
  await page.keyboard.insertText('no windows');
  console.log('ok      windows move and come to the front before the session does it');

  // The wheel, too: how far a turn of it goes is known after the first one. What is not there yet is one row's colour.
  if (packed) {
    const shot = async () => (await page.screenshot({type: 'png'})).toString('base64');
    const alike = (a, b, top, bottom) => page.evaluate(async ([a, b, top, bottom]) => {
      const [one, other] = await Promise.all([a, b].map(async data => {
        const image = await createImageBitmap(new Blob([Uint8Array.from(atob(data), c => c.charCodeAt(0))]));
        const paint = new OffscreenCanvas(image.width, image.height).getContext('2d');
        paint.drawImage(image, 0, 0);
        return paint.getImageData(0, top, 440, bottom - top).data;  // without what is seen through: there gpu.js does this
      }));
      return one.every((n, i) => n === other[i]);
    }, [a, b, top, bottom]);
    await page.mouse.move(300, 250);
    await page.keyboard.insertText('wheel');
    await until('a page to scroll', async () => await wrong(2000) === 0);
    await page.mouse.wheel(0, 100);
    await until('the first turn of the wheel', async () => await wrong(2100) === 0);
    await page.waitForTimeout(1500);
    const before = await shot();
    await page.mouse.wheel(0, 100);
    await page.waitForTimeout(250);
    assert.equal(await wrong(2100), 0, 'the session has done nothing yet');
    const early = await shot();
    await until('the second one', async () => await wrong(2200) === 0);
    await page.waitForTimeout(300);
    const after = await shot();
    assert.ok(!await alike(early, before, 40, 340) && await alike(early, after, 40, 340), 'the page has moved before the session says so');
    assert.ok(await alike(early, before, 0, 40) && await alike(early, before, 440, 480), 'and nothing else has');
    assert.equal(await page.evaluate(() => document.querySelectorAll('#scrolled canvas').length), 0);
    console.log('ok      the wheel moves the page before the session does it');
  }

  const cookie = (await context.cookies())[0];
  assert.ok(cookie.httpOnly && cookie.sameSite === 'Strict');
  const headers = {cookie: `webnt=${cookie.value}`, 'sec-websocket-key': 'x', upgrade: 'websocket', connection: 'Upgrade', origin: 'http://elsewhere.example'};
  const http = await import('node:http');
  const refused = await new Promise(done => http.get(url + 'session', {headers}, r => done(r.statusCode)).on('upgrade', () => done(101)));
  assert.equal(refused, 403);
  const proxied = await new Promise(done => http.get(url + 'session', {headers: {...headers, 'x-forwarded-host': 'elsewhere.example'}}, r => done(r.statusCode))
                                    .on('upgrade', (r, socket) => { socket.destroy(); done(101); }));
  assert.equal(proxied, 101);
  const login = await fetch(url + 'login', {method: 'POST', redirect: 'manual', headers: {'x-forwarded-proto': 'https'}, body: new URLSearchParams({password: 'right & proper'})});
  assert.match(login.headers.get('set-cookie'), /; Secure/);
  console.log('ok      not from the page of another site, but from behind a proxy');

  const second = await context.newPage();
  await second.goto(url);
  await until('who comes last has the desktop', async () => (await page.textContent('#say')).includes('another window'));
  await second.click('#ball');
  await until('the ball says who draws', async () => (await second.textContent('#card')).length > 3);
  const [worker] = await Promise.all([second.waitForEvent('worker'), second.evaluate(() => program('999'))]);
  scripts.push(worker.url());
  for (const what of ['text.js', 'desktop.js', 'ui/desktop.js', 'ui/login.js', 'ui/style.css', 'gpu.js'])  // Playwright does not see an audio worklet's
    assert(scripts.some(s => s.startsWith(`${url}${what}?v=`)), what);
  // The bundler has a hash in the names of the others.
  assert.deepEqual(scripts.filter(s => !/\?v=[0-9a-f]{12}$/.test(s) && !/-[\w-]{8}\.js$/.test(s)), []);
  console.log('ok      scripts have another address in each version');

  // On some phones a canvas is empty where another one, or itself, was painted onto it. The page notices, and does without.
  if (packed) {
    const poor = await context.newPage();
    await poor.addInitScript(() => {
      const right = CanvasRenderingContext2D.prototype.drawImage;
      CanvasRenderingContext2D.prototype.drawImage = function (from, ...where) {
        if (this.canvas.id !== 'screen' || !(from instanceof HTMLCanvasElement)) return right.call(this, from, ...where);
        this.clearRect(...where.slice(-4));
        window.lost = (window.lost ?? 0) + 1;
      };
    });
    await poor.goto(url);
    await until('a picture', () => poor.evaluate(() => Number(document.documentElement.dataset.pictures) > 0));
    let other = 0;  // photographs are only exact when the server knows that the line is good
    await until('the page in a poor browser', async () => {
      await poor.keyboard.insertText(`page ${other = other === 2000 ? 5000 : 2000}`);
      await new Promise(go => setTimeout(go, 300));
      return await wrong(other, poor) === 0;
    });
    await poor.keyboard.insertText(`page ${other - 29}`);
    await until('that it mends itself', async () => await wrong(other - 29, poor) === 0);
    const lost = await poor.evaluate(() => [window.lost, document.documentElement.dataset.bypixels].join());
    assert.match(lost, /^[1-9]\d*,true$/);
    for (const by of [other, other - 40, 999]) {
      await poor.keyboard.insertText(`page ${by}`);
      await until(`the page at ${by} in a poor browser`, async () => await wrong(by, poor) === 0);
    }
    assert.equal(await poor.evaluate(() => [window.lost, document.documentElement.dataset.bypixels].join()), lost, 'it does not try again');
    await poor.close();
    console.log('ok      a browser that loses what is painted from a canvas');
  }

  // A phone: Windows draws all of its pixels, and a finger does not bring up the keyboard.
  const pocket = await browser.newContext({viewport: {width: 412, height: 750}, deviceScaleFactor: 2.75, hasTouch: true, isMobile: true, storageState: await context.storageState()});
  const phone = await pocket.newPage();
  await phone.goto(url);
  await until("the phone's pixels", () => told.includes('z 1133 2063 264\n'));
  await until('its picture, as sharp as the screen', () => phone.evaluate(() => {
    const c = document.getElementById('screen');
    return c.width > 0 && Math.abs(c.getBoundingClientRect().width * devicePixelRatio - c.width) < 1;
  }));
  const typing = () => phone.evaluate(() => [document.activeElement.id, document.getElementById('keys').inputMode].join());
  await phone.touchscreen.tap(100, 60);
  await until('a finger, at the right pixel', () => /^F \d+ 0 275 165 1 /m.test(told));
  assert.equal(await typing(), 'keys,none');
  const ball = () => phone.locator('#ball').boundingBox();
  assert.equal(Math.round((await ball()).x), 412 - 52 - 6);
  const {x, y} = await ball();
  await phone.mouse.move(x + 26, y + 26);
  await phone.mouse.down();
  await phone.mouse.move(120, 200, {steps: 5});
  await phone.mouse.up();
  await until('the ball goes to the nearer side', async () => Math.abs((await ball()).x - 6) < 0.5);
  assert(!await phone.locator('#panel').count() || !await phone.locator('#panel').isVisible());
  await phone.locator('#ball').tap();
  await phone.waitForSelector('#panel');
  if (process.env.SHOTS) await phone.screenshot({path: path.join(process.env.SHOTS, 'ball.png')});
  const panel = await phone.locator('#panel').boundingBox();
  assert(panel.x >= 0 && panel.x + panel.width <= 412 && panel.y >= 0 && panel.y + panel.height <= 750, JSON.stringify(panel));
  await until('what comes in a second', async () => /B\/s/.test(await phone.textContent('#rate')));
  const turn = what => phone.locator(`${what} [role=switch], ${what}[role=switch]`).first().tap();
  await turn('#saving');
  await until('fewer pixels where data costs money', () => told.includes('z 618 1125 144\n'));
  await turn('#saving');
  await until('all of them again', () => told.trimEnd().split('\n').findLast(l => l.startsWith('z ')) === 'z 1133 2063 264');
  await turn('#typing');
  await until('the keyboard on the screen', async () => await typing() === 'keys,');
  await until('the panel has gone', async () => await phone.locator('#panel').count() === 0 || !await phone.locator('#panel').isVisible());
  await phone.locator('#ball').tap();
  await turn('#typing');
  await until('and away', async () => await typing() === 'keys,none');
  const sent = told.length;
  await phone.locator('#ball').tap();
  await phone.touchscreen.tap(380, 700);
  await until('a tap beside it closes it', async () => await phone.locator('#panel').count() === 0 || !await phone.locator('#panel').isVisible());
  assert(!told.slice(sent).includes(' 1\n'), 'that tap went to Windows');
  await phone.setViewportSize({width: 750, height: 412});
  await until('the phone is turned', () => told.includes('z 2063 1133 264\n'));
  await pocket.close();
  await second.reload();
  await until("the computer's again", () => told.trimEnd().split('\n').findLast(l => l.startsWith('z ')) === 'z 640 480 96');

  // A second connection for what is small: when the first one stops, the desktop goes on.
  await until('an answer', () => second.evaluate(() => !!window.webntLine));
  await second.evaluate(() => { webntLine.away = 50; open_twin(); });
  await until('a second connection', () => second.evaluate(() => twin?.readyState === WebSocket.OPEN));
  await second.evaluate(() => { socket.send = () => {}, socket.onmessage = () => {}; });
  const colour = () => second.evaluate(() => String(document.getElementById('screen').getContext('2d').getImageData(620, 460, 1, 1).data));
  for (const [what, is] of [['down', '255,255,0,255'], ['up', '0,255,255,255']]) {
    await second.keyboard[what]('F8');
    await until(`a key is ${what}, and answered, while the first connection stands still`, async () => await colour() === is);
  }
  // Seen again after the connection has died without a word: the page asks at once, and begins anew.
  const first = await second.evaluate(() => { document.dispatchEvent(new Event('visibilitychange')); twin.onmessage = () => {}; return performance.timeOrigin; });
  await second.evaluate(() => document.dispatchEvent(new Event('visibilitychange')));
  const asked = Date.now();
  await until('a page that is seen again finds that its connection is dead', () => second.evaluate(first => performance.timeOrigin !== first && document.documentElement.dataset.pictures > 0, first).catch(() => false));
  assert(Date.now() - asked < 9000, `after ${Date.now() - asked} ms`);
  // The gateway goes away for a while.
  const began = await second.evaluate(() => performance.timeOrigin);
  gateway.kill();
  await second.waitForSelector('text=Connecting again');
  gateway = serve();
  await until('the page is there again by itself', () => second.evaluate(began => performance.timeOrigin !== began && document.documentElement.dataset.pictures > 0, began).catch(() => false));
  await second.click('#ball');

  assert.equal(await second.locator('#apps').count(), 1);  // to a tab for each program
  await second.click('#logout');
  await second.waitForSelector('input[type=password]');
  assert.deepEqual(await context.cookies(), []);
  await second.reload();
  await second.waitForSelector('input[type=password]');
  console.log('ok      logged out');
  console.log('PASS: the desktop in a browser, against a stand-in for the session');
} finally {
  await browser.close();
  host.kill();
  gateway.kill();
}
