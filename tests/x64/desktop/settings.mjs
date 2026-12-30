// The page of the settings (web/desktop/settings.py, web/ui/Settings.vue) in a real browser, against apps_stand_in.py: what is kept, what the
// environment has the last word on, and that who may come in is only changed with the password for that.
//   node tests/x64/desktop/settings.mjs [folder that has node_modules/playwright [folder for pictures]]
import {execFileSync, spawn} from 'node:child_process';
import {createRequire} from 'node:module';
import {strict as assert} from 'node:assert';
import crypto from 'node:crypto';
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
  if (gateway && gateway.exitCode === null && !gateway.signalCode) {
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
  const set = (what, password) => post(JSON.stringify({set: what, password}));
  assert.equal(await post('{"set":{"udp":false}}', {}), 403);
  assert.equal(await post('', {}, 'restart'), 403);
  for (const bad of ['', '[]', '{}', '{"set":[]}', '{"set":{"udp":0}}', '{"set":{"zone":"../../etc/passwd"}}', '{"set":{"zone":["Asia/Tokyo"]}}', '{"set":{"udp":false,"x":"x"}}']) assert.equal(await post(bad), 400, bad);
  const visitors = {public: true, minutes: 7, open: true};
  for (const wrong of [undefined, '', 'another one', 5]) assert.equal(await set(visitors, wrong), 403);
  for (const bad of [{public: true}, {...visitors, minutes: 0}, {...visitors, minutes: true}, {...visitors, open: false}, {admin: 'one of its own'}, {...visitors, admin: true}]) {
    assert.equal(await set(bad, 'a password'), 400, JSON.stringify(bad));
    await new Promise(r => setTimeout(r, 1000));  // one try a second
  }
  assert.ok(!fs.existsSync(file));
  console.log('ok      nothing for another site, and nothing that is no setting');

  await flip('udp');
  await until('UDP is off, and stays so', () => fs.existsSync(file) && kept().udp === false);
  await flip('gpu');
  await until('the graphics card is off', () => kept().gpu === false && kept().udp === false);
  await flip('gpu');
  await until('and on', () => kept().gpu === true);
  const commands = async () => (await (await fetch(`${url}settings/state`, {headers: {cookie}})).json()).commands;
  assert.equal(await commands(), false, 'the experiment is on by itself');
  await flip('commands');
  await until('drawing commands are on', () => kept().commands === true);
  assert.equal(await commands(), true);
  await flip('commands');
  await until('and off', () => kept().commands === false);
  await flip('saving');
  assert.equal(await page.evaluate(() => localStorage.getItem('dockernt-saving')), '1');

  // The library's Entrance transition: the next page comes from below while the last one goes. The first has none.
  const pages = page.locator('.win-frame-navigation-page');
  const moves = () => pages.evaluateAll(all => all.flatMap(one => one.getAnimations()).length);
  assert.equal(await moves(), 0);
  const enters = page.waitForFunction(() => [...document.querySelectorAll('.win-frame-navigation-page:not(.is-leaving)')].some(one =>
    one.getAnimations().some(a => a.effect.getKeyframes().some(k => /140/.test(k.transform)))), null, {polling: 'raf'});
  await open('时间与重启');
  await enters;
  console.log('ok      the next page enters');
  await until('and the last one is gone', async () => await pages.count() === 1 && !await moves());
  await page.click('#zone');
  await page.locator('[role=option]', {hasText: '上海'}).or(page.locator('[role=option]', {hasText: 'Shanghai'})).first().click();
  await until('the time zone', () => kept().zone === 'Asia/Shanghai');
  assert.equal(String(execFileSync('python3', [path.join(web, 'settings.py'), file, 'zone'])).trim(), 'Asia/Shanghai');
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

  // Public, from the page: the gateway ends with 77 for launch/entry.sh.
  await open('管理员');
  await page.waitForSelector('#is-public [role=switch][aria-disabled=true], #is-public[role=switch][aria-disabled=true]');
  assert.equal(await page.locator('#apply').count(), 0);
  const type = async (where, what) => page.fill(`${where} input`, what);
  await type('#unlock', 'not this one');
  await page.keyboard.press('Enter');
  await page.waitForSelector('#error');
  await type('#unlock', 'a password');
  await page.keyboard.press('Enter');
  await page.waitForSelector('#apply');
  await flip('is-public');
  await flip('asks');
  await picture('access');
  const ended = new Promise(r => gateway.on('exit', r));
  await page.click('#apply');
  assert.equal(await ended, 77);
  const access = () => String(execFileSync('python3', [path.join(web, 'settings.py'), file, 'access'])).trim();
  assert.equal(access(), '1 5 1');
  await serve({}, '--public', '300', '--no-password');
  await page.waitForSelector('#applied', {timeout: 20000});
  console.log('ok      public, and all starts again for it');
  // Visitors cannot change anything, and the password goes on being what it takes.
  const before = fs.readFileSync(file, 'utf8');
  for (const what of [{udp: true}, {gpu: true}, {zone: ''}, {public: false, minutes: 5, open: false}]) {
    assert.equal(await set(what), 403);
    await new Promise(r => setTimeout(r, 1000));
  }
  const asked = told.split('U 9 0').length;
  assert.equal(await post('{}', undefined, 'restart'), 403);
  assert.equal(told.split('U 9 0').length, asked);
  assert.equal(fs.readFileSync(file, 'utf8'), before);
  await page.reload();
  await page.waitForSelector('#unlock');
  await picture('public');
  await new Promise(r => setTimeout(r, 2000));
  await type('#unlock', 'a password');
  await page.keyboard.press('Enter');
  await page.waitForSelector('#apply');
  // With the password for visitors there has to be one of its own.
  await flip('asks');
  assert.equal(await page.locator('#apply:is(:disabled, .is-disabled, [aria-disabled=true])').count(), 1);
  await page.waitForSelector('#needs-admin');
  assert.equal(await page.locator('#admin input').count(), 0, 'it can be set here');
  await picture('needs-admin');
  const own = {WEBNT_ADMIN_PASSWORD: 'only for me'};
  await serve(own, '--public', '300', '--no-password');
  await page.reload();
  await page.waitForSelector('#unlock');
  assert.equal(await page.locator('#unlock input').getAttribute('autocomplete'), 'new-password');
  await type('#unlock', 'a password');
  await page.keyboard.press('Enter');
  await page.waitForSelector('#error');
  await new Promise(r => setTimeout(r, 1000));
  await type('#unlock', 'only for me');
  await page.keyboard.press('Enter');
  await page.waitForSelector('#apply');
  await flip('asks');
  await picture('admin');
  const over = new Promise(r => gateway.on('exit', r));
  await page.click('#apply');
  assert.equal(await over, 77);
  assert.equal(access(), '1 5 0');
  assert.ok(!fs.readFileSync(file, 'utf8').includes('only for me'));
  await serve(own, '--public', '300');
  await page.waitForSelector('#applied', {timeout: 20000});
  assert.equal(await set({udp: true}, 'a password'), 403);
  await new Promise(r => setTimeout(r, 1000));
  assert.equal(await set({udp: true}, 'only for me'), 200);
  const login = password => fetch(`${url}login`, {method: 'POST', body: new URLSearchParams({password, to: '/'}), redirect: 'manual'}).then(r => !!r.headers.get('set-cookie'));
  for (const [password, right] of [['a password', true], ['only for me', true], ['neither', false]]) {
    await new Promise(r => setTimeout(r, 1000));
    assert.equal(await login(password), right, `the login with "${password}"`);
  }
  console.log('ok      the login takes either password');

  // Who has logged in: only with the administrator's password, and the address is not what a browser says of itself.
  const others = {'x-forwarded-for': '8.8.8.8, 240e:3b7:3272:d8d0::1', 'user-agent': 'Mozilla/5.0 (Linux; Android 15; Pixel 7) AppleWebKit/537.36 Chrome/140.0.0.0 Mobile Safari/537.36'};
  await new Promise(r => setTimeout(r, 1000));
  await fetch(`${url}login`, {method: 'POST', headers: others, body: new URLSearchParams({password: 'neither <b>'}), redirect: 'manual'});
  for (const wrong of [undefined, 'a password']) {
    await new Promise(r => setTimeout(r, 1000));
    assert.equal(await post(JSON.stringify({password: wrong}), undefined, 'logins'), 403);
  }
  assert.equal((await fetch(`${url}settings/logins`, {method: 'POST', body: '{"password":"only for me"}', headers: {'x-webnt': '1'}})).status, 401);
  await new Promise(r => setTimeout(r, 1000));
  const logins = await (await fetch(`${url}settings/logins`, {method: 'POST', body: '{"password":"only for me"}', headers: {cookie, 'x-webnt': '1'}})).json();
  const phoned = logins.find(l => l.ip === '240e:3b7:3272:d8d0::1');
  assert.ok(phoned?.how === 'wrong' && phoned.sure && !phoned.near, JSON.stringify(logins));
  assert.ok(logins.some(l => l.how === 'own' && l.near) && logins.some(l => l.how === 'page'));
  const listed = path.join(path.dirname(file), 'logins.json');
  assert.equal(fs.statSync(listed).mode & 0o777, 0o600);
  assert.ok(!/only for me|a password|neither/.test(fs.readFileSync(listed, 'utf8')));
  await new Promise(r => setTimeout(r, 1000));
  await page.click('#look');
  await page.waitForSelector('.login:has-text("240e:3b7:3272:d8d0::1"):has-text("Pixel 7"):has-text("密码错误")');
  await picture('logins');
  console.log('ok      who has logged in');
  await flip('is-public');
  const off = new Promise(r => gateway.on('exit', r));
  await page.click('#apply');
  assert.equal(await off, 77);
  assert.equal(access().split(' ')[0], '0');
  await serve(own);
  await page.waitForSelector('#applied', {timeout: 20000});
  console.log('ok      with a password of its own, and not public again');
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
  await small.goto(`${url}settings#admin`);
  await small.reload();
  await small.waitForSelector('#unlock');
  await picture('phone-access', small);
  assert.ok(await small.evaluate(() => document.documentElement.scrollWidth <= innerWidth), 'wider than the phone');

  // What the environment turns off stays off.
  await serve({WEBNT_UDP: '0'});
  assert.equal(await set({udp: true}), 403);
  assert.equal(await set({gpu: false}), 200);
  await page.goto(`${url}settings`);
  await page.waitForSelector('#udp.is-disabled, #udp .is-disabled, #udp [aria-disabled=true], #udp [disabled], #udp[aria-disabled=true]');
  console.log('ok      what is turned off where it is started stays off');

  // Public where it is started, with the password that visitors have, and none of its own: nobody can change it. DOCKERNT_PUBLIC=0 lets one in again.
  fs.writeFileSync(file, '{}');
  await serve({WEBNT_PUBLIC: '1'}, '--public', '300');
  assert.equal(await set({udp: true}, 'a password'), 403);
  await page.goto(`${url}settings#admin`);
  await page.reload();
  await page.waitForSelector('#shut');
  await picture('shut');
  // One that was set on the page, up to 1.0.3, is not taken any more, and that of the desktop does not take its place while it is public.
  const old = {salt: 'a', hash: crypto.scryptSync('the old one', 'a', 64, {N: 1 << 14, r: 8, p: 1}).toString('hex')};
  const tries = async (what, ...passwords) => { for (const p of passwords) { await new Promise(r => setTimeout(r, 1000)); assert.equal(await set({udp: true}, p), 403, `${what}: ${p}`); } };
  for (const options of [['--public', '300'], ['--public', '300', '--no-password']]) {
    fs.writeFileSync(file, JSON.stringify({admin: old}));
    await serve({}, ...options);
    await tries('an old one', 'the old one', 'a password');
  }
  // Nor is one that visitors know, or that is easily found.
  for (const unfit of ['a password', 'short']) {
    await serve({WEBNT_ADMIN_PASSWORD: unfit}, '--public', '300');
    await tries('unfit', unfit, 'a password');
  }
  await serve({WEBNT_PUBLIC: '0'});
  assert.equal(await set(visitors, 'a password'), 403);  // it stays off
  await new Promise(r => setTimeout(r, 1000));
  assert.equal(await set({public: false, minutes: 5, open: false}, 'a password'), 200);
  assert.ok(!('admin' in kept()));
  console.log('ok      what is said where it is started');

  // The desktop's page has the library's ring while it connects again.
  await page.goto(url);
  await until('the desktop is there', async () => await page.locator('#ring > *').count() && !await page.textContent('#say') && !await page.locator('#ring').isVisible());
  gateway.kill();
  await until('it connects again, and shows that', async () => await page.locator('#ring .win-progress-ring, #ring > *').first().isVisible() && (await page.textContent('#say')).includes('正在重新连接'));
  await picture('connects');
  await serve();
  await until('and is back', async () => !await page.textContent('#say') && !await page.locator('#ring').isVisible());
} finally {
  await browser.close();
  gateway?.kill();
  host.kill();
  fs.rmSync(folder, {recursive: true});
}
