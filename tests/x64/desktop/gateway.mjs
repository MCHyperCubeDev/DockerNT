// The gateway and its page in a real browser, against stand_in.py: who gets in, the pixels, the sound, the mouse and the keyboard.
//   node tests/x64/desktop/gateway.mjs [folder that has node_modules/playwright]
import {spawn} from 'node:child_process';
import {createRequire} from 'node:module';
import {strict as assert} from 'node:assert';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {ears, hear} from './listen.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const {chromium} = createRequire(path.resolve(process.argv[2] ?? '.', 'x.js'))('playwright');
const name = `webnt-test-${process.pid}`, port = 20000 + process.pid % 20000, url = `http://127.0.0.1:${port}/`;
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
const gateway = spawn('python3', [path.join(here, '../../../web/desktop/gateway.py'), name, '--port', port],
                      {stdio: ['ignore', 'inherit', 'inherit'], env: {...process.env, WEBNT_PASSWORD: 'right & proper'}});
const browser = await chromium.launch();
try {
  await until('the gateway answers', () => fetch(url).then(r => r.ok, () => false));
  const old = Math.floor(Date.now() / 1000) - 60;
  for (const what of ['desktop.js', 'sound.js', 'gpu.js', 'session', 'gpu/1', 'state', 'no-such-page'])
    for (const cookie of ['', 'webnt=', `webnt=${old}.0`, 'webnt=99999999999.0'])
      assert.equal((await fetch(url + what, {headers: {cookie}})).status, 401, what);
  console.log('ok      nothing without the password');

  const context = await browser.newContext({viewport: {width: 640, height: 480}});
  await ears(context);
  const page = await context.newPage();
  page.on('pageerror', e => { throw e; });
  await page.goto(url);
  await page.fill('input[type=password]', 'wrong');
  await page.keyboard.press('Enter');
  await page.waitForSelector('text=not the password');
  await page.fill('input[type=password]', 'right & proper');
  await page.keyboard.press('Enter');
  const pixel = (x, y) => page.evaluate(([x, y]) => [...document.getElementById('screen').getContext('2d').getImageData(x, y, 1, 1).data], [x, y]);
  await until('the picture, with its colours', async () => String(await pixel(300, 200).catch(() => '')) === '32,64,96,255');
  await until('the size of the page', () => told.includes('z 640 480\n'));
  await until('the pointer', () => page.evaluate(() => document.getElementById('screen').style.cursor === 'text'));

  await page.mouse.move(100, 50);
  await page.mouse.down();
  await until('a part that changed', async () => String(await pixel(100, 50)) === '255,128,0,255');
  assert.equal(String(await pixel(89, 50)), '32,64,96,255');
  await page.mouse.up();
  await until('the mouse', () => told.includes('m 100 50 0\nm 100 50 1\nm 100 50 0\n'));
  const near = (a, b) => Math.abs(a - b) < 10;
  await until('the sound, left and right, without a gap', async () => {
    const [left, right] = await hear(page);
    return near(left?.pitch, 1000) && near(right?.pitch, 3000) && Math.abs(left.loud - 8000 / 32768) < 0.01 && left.silence < 3 && right.silence < 3;
  });
  await page.mouse.wheel(0, 100);
  await until('the wheel', () => told.includes('w -120\n'));
  await page.keyboard.press('Shift+A');
  await until('keys', () => told.includes('k 160 1\nk 65 1\nk 65 0\nk 160 0\n'));
  await page.keyboard.insertText('记事本');
  await until('text of an input method', () => told.includes('t 记事本\n'));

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
  await second.mouse.move(320, 1);
  await until('the bar says who draws', async () => /^Graphics card: |^显卡：/.test(await second.textContent('#card')));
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
