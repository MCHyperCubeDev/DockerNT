// Each program in a tab of the browser (web/desktop/apps.py), in a real browser against apps_stand_in.py.
//   node tests/x64/desktop/apps.mjs [folder that has node_modules/playwright [folder for pictures]]
import {spawn} from 'node:child_process';
import {createRequire} from 'node:module';
import {strict as assert} from 'node:assert';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url)), pictures = process.argv[3];
const {chromium} = createRequire(path.resolve(process.argv[2] ?? '.', 'x.js'))('playwright');
const name = `webnt-apps-${process.pid}`, port = 20000 + process.pid % 20000, url = `http://127.0.0.1:${port}/`;
let told = '';
const until = async (what, test) => {
  for (let i = 0; i < 150; ++i) {
    if (await test()) return console.log(`ok      ${what}`);
    await new Promise(r => setTimeout(r, 100));
  }
  throw new Error(`${what}; the session was told:\n${told}`);
};
const host = spawn('python3', [path.join(here, 'apps_stand_in.py'), name], {stdio: ['ignore', 'pipe', 'inherit']});
host.stdout.on('data', d => told += d);
const gateway = spawn('python3', [path.join(here, '../../../web/desktop/gateway.py'), name, '--port', port],
                      {stdio: ['ignore', 'inherit', 'inherit'], env: {...process.env, WEBNT_PASSWORD: 'a password'}});
const browser = await chromium.launch();
try {
  await until('the gateway answers', () => fetch(url).then(r => r.ok, () => false));
  for (const what of ['apps', 'app.js', 'app/101', 'app/start/0123', 'apps/session', 'app/101/session', 'app/start/0123/session'])
    assert.equal((await fetch(url + what)).status, 401, what);
  const context = await browser.newContext({viewport: {width: 800, height: 600}, locale: 'zh-CN'});
  context.on('page', p => p.on('pageerror', e => { throw e; }));
  const list = await context.newPage();
  await list.goto(url);
  await list.fill('input[type=password]', 'a password');
  await list.keyboard.press('Enter');
  await list.waitForSelector('#screen');
  await list.goto(`${url}apps`);
  await until('the programs', async () => await list.locator('.grid a').count() === 3);
  assert.equal(await list.locator('.grid img').count(), 3);
  assert.ok(told.includes('0: z 0 0\n'));

  // The picture of the desktop, with Mica over it. What is seen is asked of the screen: that has the brush, too.
  const seen = async (x, y) => {
    const shot = (await list.screenshot({clip: {x, y, width: 1, height: 1}})).toString('base64');
    return list.evaluate(async shot => {
      const c = new OffscreenCanvas(1, 1).getContext('2d'), i = new Image();
      i.src = `data:image/png;base64,${shot}`;
      await i.decode();
      c.drawImage(i, 0, 0);
      return [...c.getImageData(0, 0, 1, 1).data];
    }, shot);
  };
  await until('the wallpaper', async () => { const [r, , b] = await seen(796, 300); return r > b; });
  const [r, g, b] = await seen(796, 300);
  assert.ok(Math.min(r, g, b) > 190, `all of the page is Mica, light, with a little of the wallpaper: ${[r, g, b]}`);
  if (pictures) {
    await list.waitForTimeout(500);
    await list.screenshot({path: path.join(pictures, 'apps-mica.png')});
  }

  const pixel = (page, x, y) => page.evaluate(([x, y]) => [...document.getElementById('screen').getContext('2d').getImageData(x, y, 1, 1).data].join(), [x, y]).catch(() => '');
  const click = async what => (await Promise.all([context.waitForEvent('page'), list.click(what)]))[0];
  const notepad = await click('.grid a:has-text("记事本")');
  await until('a program in a tab of its own', async () => await pixel(notepad, 400, 300) === '32,64,192,255');
  assert.equal(new URL(notepad.url()).pathname, '/app/101');
  assert.equal(await notepad.title(), '无标题 - 记事本');
  await until('its size is that of the tab', () => told.includes(': v 101 800 600 96\n'));
  await until('and it has the keyboard', () => /v 101 800 600 96\n(.*\n)*101: f\n/.test(told));
  await until('its icon', () => notepad.evaluate(() => document.querySelector('link[rel=icon]')?.href.startsWith('data:image/png')));

  // The browser can install it, with its own name and icon, and the list.
  const installable = async page => {
    const s = await context.newCDPSession(page), {installabilityErrors} = await s.send('Page.getInstallabilityErrors'), {url, data} = await s.send('Page.getAppManifest');
    await s.detach();
    return {why: installabilityErrors.map(e => e.errorId).filter(e => e !== 'in-incognito').join(), url, manifest: JSON.parse(data || '{}')};
  };
  for (const [page, name] of [[notepad, '记事本'], [list, 'dockerNT']]) {
    await until(`${name} can be installed`, async () => { const i = await installable(page); return !i.why && i.manifest.name === name || (told += `\n${JSON.stringify(i)}`, false); });
    const {manifest} = await installable(page);
    assert.ok(new URL(page.url()).pathname.startsWith(manifest.scope));
    for (const {src, sizes} of manifest.icons) {  // without the cookie, as browsers may ask
      const r = await fetch(new URL(src, url)), b = Buffer.from(await r.arrayBuffer());
      assert.equal(`${r.status} ${b.readUInt32BE(16)}x${b.readUInt32BE(20)}`, `200 ${sizes}`);
    }
    if (page === notepad) {
      assert.equal(manifest.start_url, `/app/start/${manifest.icons[0].src.match(/icon\/(\w+)-/)[1]}`);
      assert.equal((await fetch(new URL(manifest.icons[0].src.replace(/-(\w)/, (_, c) => c === '0' ? '-1' : '-0'), url))).status, 401);
      const middle = await page.evaluate(async src => {
        const i = new Image(), c = new OffscreenCanvas(192, 192).getContext('2d');
        i.src = src;
        await i.decode();
        c.drawImage(i, 0, 0);
        return [...c.getImageData(96, 96, 1, 1).data, ...c.getImageData(190, 190, 1, 1).data].join();
      }, manifest.icons[0].src);
      assert.equal(middle, '32,64,192,255,32,64,192,255', 'a small icon fills all of it');
    }
  }

  const explorer = await click('.grid a:has-text("File Explorer")');
  await until('a second one, whose first window was only a picture', async () => await pixel(explorer, 400, 300) === '32,160,64,255');
  assert.equal(await explorer.title(), '文档');
  assert.equal(await pixel(notepad, 400, 300), '32,64,192,255');
  await until('both are in the list', async () => await list.locator('#windows li:has-text("在标签页中")').count() === 2);
  const cards = await list.locator('#windows li').evaluateAll(all => all.map(e => e.getBoundingClientRect()).map(({x, y}) => ({x, y})));
  assert.ok(cards.every((c, i) => c.y === cards[0].y && (!i || c.x > cards[i - 1].x)), 'they are side by side');
  if (pictures) await list.screenshot({path: path.join(pictures, 'apps-list.png')});
  if (pictures) {
    await list.setViewportSize({width: 390, height: 800});
    await list.screenshot({path: path.join(pictures, 'apps-phone.png')});
    await list.setViewportSize({width: 800, height: 600});
  }

  await notepad.bringToFront();
  await notepad.mouse.click(100, 50);
  await until('the mouse goes to the window of the tab', async () => await pixel(notepad, 100, 50) === '255,255,0,255');
  assert.equal(await pixel(explorer, 100, 50), '32,160,64,255');
  await explorer.mouse.move(300, 200);
  await notepad.mouse.wheel(0, 100);  // its mouse has not moved since the click
  await until('the wheel turns what the mouse is over in this tab', () => told.includes('101: m 100 50 0\n101: w -120\n'));
  await notepad.keyboard.press('Shift+A');
  await until('keys too', () => told.includes('101: k 65 1\n'));
  await notepad.keyboard.press('F2');
  await until('another title', async () => await notepad.title() === '笔记.txt - 记事本');
  await notepad.setViewportSize({width: 700, height: 500});
  await until('another size', () => told.includes('101: v 101 700 500 96\n'));
  await until('and its picture', () => notepad.evaluate(() => document.getElementById('screen').width === 700));

  const [second] = await Promise.all([context.waitForEvent('page'), notepad.keyboard.press('F3')]);
  await until('a window that a program opens has a tab too', async () => await pixel(second, 400, 300) === '160,32,128,255');
  // Where the browser does not let the page do that.
  await notepad.evaluate(() => { window.open = () => null; });
  await notepad.bringToFront();
  await notepad.keyboard.press('F3');
  await until('or a note says so', async () => (await notepad.locator('#note').textContent()).includes('第二个窗口'));
  if (pictures) await notepad.screenshot({path: path.join(pictures, 'apps-note.png')});
  await notepad.click('#note button:last-of-type');
  assert.ok(await notepad.locator('#note').isHidden());

  await notepad.keyboard.press('F6');
  await list.bringToFront();
  await until('another wallpaper is there at once', async () => { const [r, , b] = await seen(796, 300); return b > r; });
  await notepad.bringToFront();

  const from = told.length;
  await notepad.keyboard.press('F5');
  await until('minimized', async () => (await notepad.locator('#note').textContent()).includes('最小化'));
  await notepad.click('#note button');
  await until('and back', () => told.slice(from).includes('101: f\n'));

  await notepad.reload();
  await until('reloading does not start it again', async () => await pixel(notepad, 400, 300) === '32,64,192,255');
  assert.equal(told.split('launch\tC:\\menu\\Notepad.lnk').length, 2);

  await Promise.all([explorer.waitForEvent('close'), explorer.keyboard.press('F4')]);
  console.log('ok      a tab closes with its program, and does not show an older window of it');
  await second.close();
  await until('closing a tab leaves the window open', async () => await list.locator('#windows li').count() === 4 && await list.locator('#windows li:has-text("在标签页中")').count() === 1);
  await list.click('#windows li:has-text("第二个窗口") button >> nth=0');
  await until('the list can close it', async () => await list.locator('#windows li').count() === 3);

  const again = await context.newPage();
  await again.goto(`${url}app/101`);
  await until('who comes last has the window', async () => (await notepad.locator('#note').textContent()).includes('别的标签页'));
  await until('and shows it', async () => await pixel(again, 400, 300) === '32,64,192,255');
  await again.goto(`${url}app/9999`);
  await until('a window that is not there', async () => (await again.locator('#note').textContent()).includes('已关闭'));
  await again.goto(`${url}app/start/0123`);
  await until('a program that is not there', async () => (await again.locator('#note').textContent()).includes('没有这个程序'));

  await notepad.click('#note button');
  await until('it can be taken back', async () => await pixel(notepad, 400, 300) === '32,64,192,255');
  const sharp = await (await browser.newContext({viewport: {width: 600, height: 400}, deviceScaleFactor: 2, locale: 'zh-CN', storageState: await context.storageState()})).newPage();
  await sharp.goto(`${url}app/101`);
  await until('as sharp as the screen is', () => told.includes('v 101 1200 800 192\n') && sharp.evaluate(() => {
    const c = document.getElementById('screen');
    return c.width === 1200 && c.getBoundingClientRect().width === 600 && document.body.style.overflow === '';
  }));
  await sharp.mouse.click(300, 200);
  await until('and the mouse is where it points', () => told.includes('101: m 600 400 1\n'));
  // Saving of mobile data, chosen before the program is started, holds for the window that comes later.
  await sharp.evaluate(() => localStorage.setItem('dockernt-saving', '1'));
  await sharp.goto(`${url}app/${(await list.locator('.grid a:has-text("记事本")').getAttribute('href')).split('/app/')[1]}`);
  await until('fewer pixels where data costs money', () => sharp.evaluate(() => document.getElementById('screen').width === 900));
  await until('and what goes over the line is counted', () => sharp.evaluate(() => window.webntLine?.rate >= 0));
  await sharp.keyboard.press('F4');
  await until('it closes', async () => await sharp.isClosed() || (await sharp.locator('#note').textContent()).includes('已关闭'));
  await sharp.context().close();
  await notepad.click('#note button');
  await until('the first tab has it again', async () => await pixel(notepad, 400, 300) === '32,64,192,255');
  // What is installed asks for the password when the last one is too long ago, and goes on where it was to begin.
  const later = await (await browser.newContext({viewport: {width: 640, height: 480}, locale: 'zh-CN'})).newPage(), begin = (await list.locator('.grid a:has-text("记事本")').getAttribute('href'));
  await later.goto(url + begin.slice(1));
  await later.fill('input[type=password]', 'wrong');
  await later.keyboard.press('Enter');
  await later.waitForSelector('text=密码不对');
  await later.fill('input[type=password]', 'a password');
  await later.keyboard.press('Enter');
  await until('an installed program begins after the password', async () => await pixel(later, 400, 300) === '32,64,192,255');
  await later.keyboard.press('F4');
  await later.context().close();
  const desktop = await context.newPage();
  await desktop.goto(url);
  await until('the desktop ends the tabs', async () => (await notepad.locator('#note').textContent()).includes('桌面模式') && (await list.textContent('#ended')).includes('桌面'));
  await until('and shows itself', () => desktop.evaluate(() => document.getElementById('screen').width === 640));
  await notepad.click('#note button');
  await until('a tab ends the desktop', async () => (await desktop.textContent('#say')).includes('另一个窗口') && !await desktop.locator('#ring').isVisible() && await pixel(notepad, 400, 300) === '32,64,192,255');
  await list.reload();
  await until('the list is there again', async () => await list.locator('.grid a').count() === 3 && await list.locator('#windows li').count() === 3);
  await until('with the wallpaper', () => list.locator('#wallpaper').isVisible());
  console.log('PASS: each program in a tab, against a stand-in for the session');
} finally {
  await browser.close();
  host.kill();
  gateway.kill();
}
