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
  // One that has been minimized since before the page was there, with what Windows kept.
  await program(3).hover();
  await until('a picture of a minimized window', async () => await previews.count() === 1 && await colour(0) === '48,119,80');
  await program(0).hover();
  await until('and of the others again', async () => await previews.count() === 2);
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

  await page.mouse.click(200, 780, {button: 'right'});
  const manager = page.getByRole('menuitem', {name: '任务管理器'});
  await manager.waitFor({timeout: 5000});
  await shot('menu-bar');
  from = told.length;
  await manager.click();
  await until('Task Manager, from the menu of the empty part', said(from, 'U 6 0\n'));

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
  // WinUI's scroll bar, not the browser's: a line that gets wide under the mouse, and can be taken.
  const bar = start.locator('.body [role=scrollbar]'), port = start.locator('.body .win-scroll-viewer-viewport'), down = () => port.evaluate(e => e.scrollTop);
  await port.evaluate(e => e.scrollTo(0, 0));
  assert.equal(await port.evaluate(e => e.offsetWidth - e.clientWidth), 0, 'the browser shows a scroll bar of its own');
  await start.locator('#pinned').hover();
  await page.mouse.wheel(0, 300);
  await until('the wheel moves it', async () => await down() > 200);
  await until('with a scroll bar', () => bar.isVisible());
  await shot('scrolling');
  const track = await bar.boundingBox();
  await page.mouse.move(track.x + track.width / 2, track.y + track.height / 3, {steps: 5});
  await page.waitForTimeout(700);
  await shot('scrollbar');
  const at_first = await down();
  await page.mouse.down();
  await page.mouse.move(track.x + track.width / 2, track.y + track.height * .7, {steps: 8});
  await page.mouse.up();
  await until('and that can be taken', async () => await down() > at_first + 100);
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

  // ---- as large as the real one: what tests/win11/measure.ps1 has read from Windows 11 25H2 at 1024 x 768 ----
  await enter({viewport: {width: 1024, height: 768}});
  await until('on a small screen', async () => await page.locator('.program').count() === 4);
  await page.locator('#start').click();
  await until('Start there', () => page.locator('#start-menu').isVisible());
  await page.waitForTimeout(500);
  const at = selector => page.locator(selector).first().evaluate(e => { const r = e.getBoundingClientRect(); return [r.x, r.y, r.width, r.height]; });
  const row = (await at('#start'))[0] - 137;  // the real one has more programs, so its row begins elsewhere
  const real = {
    '#taskbar': [0, 720, 1024, 48], '#start': [row + 137, 724, 40, 40], '#search': [row + 182, 728, 220, 32], '#view': [row + 406, 724, 40, 40],
    '#view svg': [row + 414, 732, 24, 24], '.program': [row + 450, 724, 40, 40], '.program img': [row + 458, 732, 24, 24], '.program i': [row + 467, 760, 6, 3],
    '.program.front i': [row + 550, 760, 16, 3], '#notes': [984, 724, 24, 40], '#show-desktop': [1012, 720, 12, 48], '#start-menu': [192, 49, 640, 659],
    '#start-menu .search': [192, 49, 640, 64], '#start-menu .win-textbox-border': [224, 65, 576, 32], '#pinned button img': [256, 189, 32, 32],
    '.foot': [192, 643, 640, 65], '#power': [740, 655, 40, 40]};
  await shot('real-size');
  const off = [];
  for (const [what, place] of Object.entries(real)) {
    const by = (await at(what)).map((n, i) => Math.round((n - place[i]) * 10) / 10);
    console.log(`        ${what}: ${by.some(Boolean) ? `off by ${by}` : 'the same'}`);
    if (by.some(n => Math.abs(n) > 1.5)) off.push(what);
  }
  assert.deepEqual(off, [], 'is not where the real one has it');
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
  await page.touchscreen.tap(206, 200);
  // A finger that stays, as Safari tells it: without a word about a menu.
  const hold = async selector => {
    const {x, y, width, height} = await page.locator(selector).first().boundingBox(), line = await page.context().newCDPSession(page);
    await page.evaluate(() => addEventListener('contextmenu', e => { if (e.isTrusted) e.preventDefault(), e.stopImmediatePropagation(); }, {capture: true, once: true}));
    await line.send('Input.dispatchTouchEvent', {type: 'touchStart', touchPoints: [{x: x + width / 2, y: y + height / 2}]});
    await page.waitForTimeout(800);
    await line.send('Input.dispatchTouchEvent', {type: 'touchEnd', touchPoints: []});
  };
  await hold('#clock');
  await until('a finger that stays opens the menu', () => page.getByRole('menuitem', {name: '任务管理器'}).isVisible());
  await shot('phone-menu');
  assert.ok(!told.slice(-30).includes('U 15'), 'it is no click');
  await page.touchscreen.tap(206, 200);
  await hold('.program');
  await until('also that of a program', () => page.getByText('关闭所有窗口').isVisible());
  await page.touchscreen.tap(206, 200);
  await page.locator('#start').tap();
  await until('Start on a phone', async () => await page.locator('#start-menu #pinned button').count() === 12);
  const all = await page.locator('#start-menu').boundingBox();
  assert.ok(all.x >= 0 && all.x + all.width <= page.viewportSize().width && all.y >= 0, JSON.stringify(all));
  await shot('phone-start');
  const hand = await page.context().newCDPSession(page);
  await hand.send('Input.dispatchTouchEvent', {type: 'touchStart', touchPoints: [{x: 200, y: 500}]});
  for (let y = 490; y > 250; y -= 15) {
    await hand.send('Input.dispatchTouchEvent', {type: 'touchMove', touchPoints: [{x: 200, y}]});
    await page.waitForTimeout(16);
  }
  await until('a finger moves it', () => page.locator('#start-menu .body .win-scroll-viewer-viewport').evaluate(e => e.scrollTop > 100));
  await until('with a thin line beside it', () => page.locator('#start-menu .body [role=scrollbar]').evaluate(e => e.dataset.indicatorState === 'TouchIndicator'));
  await hand.send('Input.dispatchTouchEvent', {type: 'touchEnd', touchPoints: []});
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
