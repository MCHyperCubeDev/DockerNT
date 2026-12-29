// The page of the settings (web/desktop/settings.py, web/ui/Settings.vue) in a real browser, against apps_stand_in.py: what is kept, what the
// environment has the last word on, and that nobody can set anything while it is public.
//   node tests/x64/desktop/settings.mjs [folder that has node_modules/playwright [folder for pictures]]
import {execFileSync, spawn} from 'node:child_process';
import {createRequire} from 'node:module';
import {strict as assert} from 'node:assert';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url)), web = path.join(here, '../../../web/desktop'), pictures = process.argv[3];
const {chromium, devices} = createRequire(path.resolve(process.argv[2] ?? '.', 'x.js'))('playwright');
const name = `webnt-settings-${process.pid}`, port = 20000 + process.pid % 20000, url = `http://127.0.0.1:${port}/`;
const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'webnt-settings-')), file = path.join(folder, 'settings.json');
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
const kept = () => JSON.parse(fs.readFileSync(file, 'utf8'));
let gateway;
async function serve(more = {}, ...options) {
  if (gateway) {
    const ended = new Promise(r => gateway.on('exit', r));
    gateway.kill();
    await ended;
  }
  const env = {...process.env, WEBNT_PASSWORD: 'a password', WEBNT_COOKIE: 'for this test', WEBNT_SETTINGS: file, WEBNT_GPU: `${name}.gpu`, ...more};
  gateway = spawn('python3', [path.join(web, 'gateway.py'), name, '--port', port, ...options], {stdio: ['ignore', 'inherit', 'inherit'], env});
  for (let i = 0; i < 100 && !await fetch(url).then(r => r.ok, () => false); ++i) await new Promise(r => setTimeout(r, 100));
}
const browser = await chromium.launch();
try {
  await serve();
  for (const [what, method] of [['settings/state', 'GET'], ['settings/state', 'POST'], ['settings/restart', 'POST'], ['settings/wallpaper', 'GET'], ['settings', 'GET']])
    assert.equal((await fetch(url + what, {method, headers: {'x-webnt': '1'}})).status, 401, what);
  console.log('ok      nothing without the password');

  const context = await browser.newContext({viewport: {width: 1280, height: 800}, locale: 'zh-CN', deviceScaleFactor: pictures ? 2 : 1});
  context.on('page', p => p.on('pageerror', e => { throw e; }));
  const page = await context.newPage();
  page.setDefaultTimeout(10000);
  page.on('console', m => { if (m.type() === 'error' || m.type() === 'warning') console.log(`[page] ${m.text()}`); });
  const picture = async (name, on = page) => { if (pictures) await on.waitForTimeout(800), await on.screenshot({path: path.join(pictures, `settings-${name}.png`)}); };
  const open = what => page.locator('.win-nav-item', {hasText: what}).first().click();
  const flip = what => page.locator(`#${what} [role=switch], #${what}[role=switch]`).first().click();
  await page.goto(`${url}settings?from=%2Fapps`);
  await page.fill('input[type=password]', 'a password');
  await page.keyboard.press('Enter');
  await page.waitForSelector('#udp');
  await page.waitForSelector('#wallpaper');
  await picture('display');

  const cookie = (await context.cookies()).map(c => `${c.name}=${c.value}`).join('; ');
  const post = (body, headers = {'x-webnt': '1'}, what = 'state') => fetch(`${url}settings/${what}`, {method: 'POST', body, headers: {cookie, ...headers}}).then(r => r.status);
  assert.equal(await post('{"udp":false}', {}), 403);
  assert.equal(await post('', {}, 'restart'), 403);
  for (const bad of ['', '[]', '{}', '{"udp":0}', '{"public":false}', '{"zone":"../../etc/passwd"}', '{"zone":["Asia/Tokyo"]}', '{"udp":false,"password":"x"}']) assert.equal(await post(bad), 400, bad);
  assert.ok(!fs.existsSync(file));
  console.log('ok      nothing for another site, and nothing that is no setting');

  await flip('udp');
  await until('UDP is off, and stays so', () => fs.existsSync(file) && kept().udp === false);
  await flip('gpu');
  await until('the graphics card is off', () => kept().gpu === false && kept().udp === false);
  await flip('gpu');
  await until('and on', () => kept().gpu === true);
  await flip('saving');
  assert.equal(await page.evaluate(() => localStorage.getItem('dockernt-saving')), '1');

  await open('时间与重启');
  await page.click('#zone');
  await page.locator('[role=option]', {hasText: '上海'}).or(page.locator('[role=option]', {hasText: 'Shanghai'})).first().click();
  await until('the time zone', () => kept().zone === 'Asia/Shanghai');
  assert.equal(String(execFileSync('python3', [path.join(web, 'settings.py'), file])).trim(), 'Asia/Shanghai');
  await page.waitForSelector('#needed');
  await picture('time');
  await page.click('#restart');
  await until('Windows is told to restart', () => told.includes('U 9 0\n'));
  await serve();
  await page.waitForSelector('#restarted', {timeout: 20000});
  assert.equal(await page.locator('#needed').count(), 0);
  console.log('ok      the page says when it is back');
  await page.reload();
  await page.waitForSelector('text=时区');
  assert.match(await page.locator('#zone').innerText(), /UTC\+08:00/);
  await open('访问权限');
  await page.click('#how');
  await picture('access');
  await open('关于');
  await picture('about');
  await page.locator('.win-nav-back-button').click();
  await page.waitForURL(`${url}apps`);
  await page.click('#settings');
  await page.waitForURL(/settings\?from=%2Fapps/);
  await page.waitForSelector('#udp');
  await page.goto(`${url}settings?from=https%3A%2F%2Fexample.com`);
  await page.waitForSelector('#udp');
  await page.locator('.win-nav-back-button').click();
  await page.waitForURL(url);
  console.log('ok      back to where it was opened, and nowhere else');

  const phone = await browser.newContext({...devices['Pixel 7'], locale: 'zh-CN'});
  await phone.addCookies(await context.cookies());
  const small = await phone.newPage();
  await small.goto(`${url}settings`);
  await small.waitForSelector('#udp');
  await small.waitForSelector('#wallpaper');
  await picture('phone', small);
  assert.ok(await small.evaluate(() => document.documentElement.scrollWidth <= innerWidth), 'wider than the phone');

  // What the environment turns off stays off.
  await serve({WEBNT_UDP: '0'});
  assert.equal(await post('{"udp":true}'), 403);
  assert.equal(await post('{"gpu":false}'), 200);
  await page.goto(`${url}settings`);
  await page.waitForSelector('#udp.is-disabled, #udp .is-disabled, #udp [aria-disabled=true], #udp [disabled], #udp[aria-disabled=true]');
  console.log('ok      what is turned off where it is started stays off');

  await serve({}, '--public', '300', '--no-password');
  const before = fs.readFileSync(file, 'utf8');
  for (const body of ['{"udp":true}', '{"gpu":true}', '{"zone":""}']) assert.equal(await post(body), 403);
  const asked = told.split('U 9 0').length;
  assert.equal(await post('', undefined, 'restart'), 403);
  assert.equal(told.split('U 9 0').length, asked);
  assert.equal(fs.readFileSync(file, 'utf8'), before);
  await page.goto(`${url}settings#access`);
  await page.reload();
  await page.waitForSelector('#public');
  assert.match(await page.locator('#is-public').innerText(), /断开 5 分钟后还原/);
  assert.match(await page.locator('#asks').innerText(), /不需要/);
  await picture('public');
  console.log('ok      while it is public nothing can be set');
} finally {
  await browser.close();
  gateway?.kill();
  host.kill();
  fs.rmSync(folder, {recursive: true});
}
