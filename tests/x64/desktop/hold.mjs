// A program that holds the mouse, as games do that turn their view by it: the page holds it too, and says how far it goes.
//   node tests/x64/desktop/hold.mjs [folder that has node_modules/playwright]
import {spawn} from 'node:child_process';
import {createRequire} from 'node:module';
import {strict as assert} from 'node:assert';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const {chromium} = createRequire(path.resolve(process.argv[2] ?? '.', 'x.js'))('playwright');
const name = `webnt-hold-${process.pid}`, port = 20000 + process.pid % 20000, url = `http://127.0.0.1:${port}/`;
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
                      {stdio: ['ignore', 'inherit', 'inherit'], env: {...process.env, WEBNT_UDP: '0', WEBNT_PASSWORD: 'x', WEBNT_COOKIE: 'for this test'}});
const browser = await chromium.launch();
try {
  await until('the gateway answers', () => fetch(url).then(r => r.ok, () => false));
  const context = await browser.newContext({viewport: {width: 640, height: 480}});
  await context.addInitScript(() => addEventListener('DOMContentLoaded', () => document.head.append(Object.assign(document.createElement('style'), {textContent: '#bar, #ball { display: none }'}))));
  const page = await context.newPage(), errors = [];
  page.on('pageerror', e => errors.push(e));
  await page.goto(url);
  await page.fill('input[type=password]', 'x');
  await page.keyboard.press('Enter');
  await page.waitForFunction(() => Number(document.documentElement.dataset.pictures) > 0);
  const locked = () => page.evaluate(() => document.pointerLockElement?.id ?? '');
  const mouse = from => told.slice(from).split('\n').filter(l => /^[mR] /.test(l));
  const gone = from => mouse(from).filter(l => l[0] === 'R').map(l => l.split(' ').slice(1).map(Number)).reduce(([x, y], [dx, dy]) => [x + dx, y + dy], [0, 0]).join();
  const hold = on => page.keyboard.insertText(`hold ${on}`);

  await page.mouse.move(300, 200);
  await page.mouse.down();
  await page.mouse.up();
  await until('a click', () => told.includes('m 300 200 1\nm 300 200 0\n'));
  await hold(1);
  await until('the browser holds the mouse for a program that does', async () => await locked() === 'screen');
  let from = told.length;
  for (const [x, y] of [[310, 195], [330, 205], [100, 50], [101, 50]]) await page.mouse.move(x, y);
  await until('how far it went, not where it is', () => gone(from) === '-199,-150');
  await page.mouse.down({button: 'right'});
  await page.mouse.up({button: 'right'});
  await until('its buttons', () => mouse(from).slice(-2).join() === 'R 0 0 2,R 0 0 0');
  assert.ok(mouse(from).every(l => l[0] === 'R'), 'no place is told');
  await page.mouse.wheel(0, 100);
  await until('its wheel', () => told.slice(from).includes('w -120\n'));

  // The browser takes it back on Escape, and does not tell the page of the key. Playwright's browser has no such key.
  from = told.length;
  await page.evaluate(() => document.exitPointerLock());
  await until('Escape is for the program too', () => told.slice(from).includes('k 27 1\nk 27 0\n'));
  await page.mouse.move(100, 50);  // the browser says nothing of the first one
  await page.waitForTimeout(200);
  const free = told.length;
  await page.mouse.move(120, 60);
  await until('it still says how far', () => gone(free) === '20,10');
  assert.equal(await locked(), '');
  await page.mouse.down();
  await page.mouse.up();
  await until('a click brings it back, when the browser allows it again', async () => await locked() === 'screen');

  from = told.length;
  await hold(0);
  await until('it is free when the program lets it go', async () => await locked() === '');
  await page.mouse.move(200, 210);
  await until('where it is counts again', () => mouse(from).at(-1) === 'm 200 210 0');
  assert.ok(!told.slice(from).includes('k 27'), 'no Escape when it was the program');
  assert.deepEqual(errors, []);
  console.log('PASS');
} finally {
  await browser.close();
  gateway.kill();
  host.kill();
}
