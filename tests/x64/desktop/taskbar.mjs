// The page's taskbar and Start (web/ui/Taskbar.vue), in a real browser against taskbar_stand_in.py.
//   node tests/x64/desktop/taskbar.mjs [folder that has node_modules/playwright [folder for pictures]]
import {spawn} from 'node:child_process';
import {createRequire} from 'node:module';
import {strict as assert} from 'node:assert';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url)), pictures = process.argv[3];
const {chromium, devices} = createRequire(path.resolve(process.argv[2] ?? '.', 'x.js'))('playwright');
const name = `webnt-taskbar-${process.pid}`, port = 20000 + process.pid % 20000, url = `http://127.0.0.1:${port}/`;
let told = '';
const until = async (what, test) => {
  for (let i = 0; i < 100; ++i) {
    if (await test()) return console.log(`ok      ${what}`);
    await new Promise(r => setTimeout(r, 100));
  }
  throw new Error(`${what}; the session was told:\n${told.slice(-1500)}`);
};
const host = spawn('python3', [path.join(here, 'taskbar_stand_in.py'), name], {stdio: ['ignore', 'pipe', 'inherit']});
host.stdout.on('data', d => told += d);
const gateway = spawn('python3', [path.join(here, '../../../web/desktop/gateway.py'), name, '--port', port],
                      {stdio: ['ignore', 'inherit', 'inherit'], env: {...process.env, WEBNT_PASSWORD: 'a password'}});
const browser = await chromium.launch(), wrong = [];
let page;
const shot = async what => { if (pictures) await page.waitForTimeout(400), await page.screenshot({path: path.join(pictures, `${what}.png`)}); };
const enter = async options => {
  const context = await browser.newContext({locale: 'zh-CN', ...options});
  page = await context.newPage();
  page.on('pageerror', e => wrong.push(e));
  page.on('console', m => { if (m.type() === 'error' || m.text().includes('[Vue')) wrong.push(m.text()); });
  await page.goto(url);
  await page.fill('input[type=password]', 'a password');
  wrong.length = 0;  // the login page asks before it is let in
  await page.keyboard.press('Enter');
  await page.waitForSelector('#taskbar');
};
const said = (from, line) => () => told.slice(from).includes(line);
try {
  await until('the gateway answers', () => fetch(url).then(r => r.ok, () => false));
  await enter({viewport: {width: 1280, height: 800}, deviceScaleFactor: 1});
  const program = n => page.locator('.program').nth(n), previews = page.locator('.preview'), start = page.locator('#start-menu');
  await until('a button for each program', async () => await page.locator('.program').count() === 4);
  await until('their icons', async () => await page.locator('.program img').count() === 4);
  await until('the notification area', async () => await page.locator('.tray img').count() === 2);
  assert.equal(await page.locator('.program.front').count(), 1);
  const box = await page.locator('#taskbar').boundingBox();
  assert.deepEqual([box.y, box.height, box.width], [752, 48, 1280]);
  // WinUI's own acrylic: what is behind it is blurred, and its colours come through.
  assert.match(await page.locator('#taskbar').evaluate(bar => [bar, ...bar.querySelectorAll('*')].map(e => getComputedStyle(e).backdropFilter).join()), /blur|acrylic/);
  await shot('desktop');

  // ---- the windows ----
  await program(0).hover();
  await until('a picture of each window of a program', async () => await previews.count() === 2);
  const colour = n => previews.nth(n).locator('canvas').evaluate(c => c.width > 9 ? [...c.getContext('2d').getImageData(c.width >> 1, c.height * 3 >> 2, 1, 1).data].slice(0, 3).join() : '');
  await until('what the session says they look like', async () => await colour(0) === '243,119,243' && await colour(1) === '224,119,240');
  await shot('previews');
  let from = told.length;
  await previews.nth(1).click();
  await until('a click on it brings the window', said(from, 'U 2 102\n'));
  await until('the pictures go', async () => await previews.count() === 0 || !await previews.first().isVisible());
  from = told.length;
  await program(2).locator('button').click();
  await until('a button brings its window', said(from, 'U 2 103\n'));
  await until('which is in front', () => program(2).evaluate(e => e.classList.contains('front')));
  from = told.length;
  await program(2).locator('button').click();
  await until('and again: it is minimized', said(from, 'U 3 103\n'));
  await page.mouse.move(640, 300);
  await page.waitForTimeout(500);
  await program(2).hover();
  await until('its last picture, though it is minimized', async () => await previews.count() === 1 && await colour(0).catch(() => '') !== '');
  from = told.length;
  await previews.first().hover();
  await previews.first().locator('button').click();
  await until('it can be closed there', said(from, 'x 103\n'));
  await until('and has no button any more', async () => await page.locator('.program').count() === 3);
  assert.ok(!told.slice(from).includes('U 2 103'));
  await page.mouse.move(640, 300);
  await program(0).click({button: 'right'});
  await page.getByText('关闭所有窗口').waitFor();
  await shot('menu');
  await page.keyboard.press('Escape');

  // ---- what is pinned to the taskbar ----
  from = told.length;
  await program(1).locator('button').click();
  await until('a program that is pinned starts', said(from, 'U 10 '));
  await program(1).click({button: 'right'});
  await page.getByText('从任务栏取消固定').click();
  await until('and can be taken away', async () => await page.locator('.program').count() === 2);

  // ---- Start ----
  await page.locator('#start').click();
  await until('Start, with what is pinned', async () => await start.locator('#pinned button').count() === 12);
  await shot('start');
  await until('the field has the keyboard', () => page.evaluate(() => document.activeElement?.closest('.search') !== null));
  await page.keyboard.type('no');
  await until('a search', async () => (await start.locator('.list button').allTextContents()).map(s => s.trim()).join() === 'Notepad,Sticky Notes');
  await shot('search');
  from = told.length;
  await page.keyboard.press('Enter');
  await until('Enter starts it', said(from, 'U 10 '));
  await until('and Start goes', () => start.isHidden());
  assert.ok(!told.slice(from).includes('k '), 'the session gets no keys that are for Start');
  await page.locator('#start').click();
  await until('all programs, by letter', async () => await start.locator('#everything button').count() === 20 && (await start.locator('h3').allTextContents()).join('') === 'CDEFGMNPRSTVWX');
  await start.locator('#everything').evaluate(e => e.previousElementSibling.scrollIntoView());
  await shot('all');
  await page.locator('#more').click();
  await until('all that is pinned', async () => await start.locator('#pinned button').count() === 14);
  await start.locator('#pinned button').first().click({button: 'right'});
  from = told.length;
  await page.getByText('从“开始”屏幕取消固定').click();
  await until('one is not pinned any more', async () => said(from, 'U 12 ')() && await start.locator('#pinned button').count() === 13);
  await page.locator('#power').click();
  await page.getByText('重启').waitFor();
  await shot('power');
  await page.keyboard.press('Escape');
  await page.keyboard.press('Escape');
  await until('Escape closes it', () => start.isHidden());
  from = told.length;
  await page.mouse.click(1000, 100);
  await page.keyboard.press('a');
  await until('then keys are for Windows', said(from, 'k 65 1\n'));
  await page.keyboard.press('F10');
  await until('the session can open Start', () => start.isVisible());
  await page.mouse.click(1000, 100);
  await until('a click beside it closes it', () => start.isHidden());
  await page.keyboard.press('Meta');
  await until('so does the Windows key open it', () => start.isVisible());
  await page.keyboard.press('Meta');
  await until('and close it', () => start.isHidden());

  // ---- the corner ----
  from = told.length;
  await page.locator('.tray').nth(1).click({button: 'right'});
  await until('the menu of an icon, where that is', () => {
    const at = BigInt(told.slice(from).match(/U 14 (\d+)/)?.[1] ?? 0);
    return at >> 32n === 1n && (at >> 16n & 0xffffn) === 756n && (at & 0xffffn) > 1000n;
  });
  await page.locator('#show-desktop').click();
  await until('the desktop', said(from, 'U 4 0\n'));
  await page.keyboard.press('F11');
  await until('nothing over a program that has all of the screen', () => page.locator('#taskbar').isHidden());
  assert.deepEqual(wrong, []);
  await page.context().close();

  // ---- a phone ----
  const {defaultBrowserType, ...phone} = devices['Pixel 7'];
  await enter(phone);
  await until('on a phone', async () => await page.locator('.program').count() === 4 && await page.locator('.tray img').count() === 2);
  assert.ok(await page.evaluate(() => document.querySelector('.corner').getBoundingClientRect().right <= innerWidth && document.documentElement.scrollWidth <= innerWidth));
  await shot('phone');
  await page.locator('.program').first().tap();
  await until('a tap shows the windows of a program', async () => await page.locator('.preview').count() === 2);
  await shot('phone-previews');
  await page.locator('#start').tap();
  await until('Start on a phone', async () => await page.locator('#start-menu #pinned button').count() === 12);
  const all = await page.locator('#start-menu').boundingBox();
  assert.ok(all.x >= 0 && all.x + all.width <= page.viewportSize().width && all.y >= 0, JSON.stringify(all));
  await shot('phone-start');
  assert.deepEqual(wrong, []);
} catch (error) {
  await shot('failed').catch(() => {});
  console.error(wrong);
  throw error;
} finally {
  await browser.close();
  gateway.kill();
  host.kill();
}
