// The page that asks where Windows comes from, in a real browser, with a program in place of entry.sh.
//   node tests/x64/desktop/setup.mjs [folder that has node_modules/playwright] [folder for pictures]
import {spawn} from 'node:child_process';
import {createRequire} from 'node:module';
import {strict as assert} from 'node:assert';
import {createHmac} from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url)), web = path.join(here, '../../../web/desktop');
const {chromium} = createRequire(path.resolve(process.argv[2] ?? '.', 'x.js'))('playwright');
const pictures = process.argv[3];
const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'webnt-setup-')), host = path.join(folder, 'host'), hives = path.join(host, 'hives');
fs.mkdirSync(hives, {recursive: true});
const go = path.join(folder, 'go'), entry = path.join(folder, 'entry.sh');
fs.writeFileSync(entry, `#!/bin/bash
echo "$@" >> ${folder}/calls
case $1 in
download)
    echo step download; echo total 6326574815; echo done 2404098430
    while [[ ! -e ${go} ]]; do sleep 0.1; done; rm ${go}
    echo error Microsoft does not have this file any more; exit 1 ;;
image) echo step install; cmp "$WEBNT_IMAGE" ${folder}/windows.iso && echo same >> ${folder}/calls; exit 1 ;;
x86)
    echo step copy; echo total 1200000000; echo done 600000000
    while [[ ! -e ${go} ]]; do sleep 0.1; done; rm ${go}
    [[ -e ${folder}/other ]] || exit 0
    echo "error The installed Windows is another one than the image has."; exit 1 ;;
local)
    echo step copy; echo total 3388000000; echo done 1897280000
    while [[ ! -e ${go} ]]; do sleep 0.1; done ;;
esac
`, {mode: 0o755});
const port = 20000 + process.pid % 20000, url = `http://127.0.0.1:${port}/`;
const env = {...process.env, WEBNT_PASSWORD: 'a password', WEBNT_COOKIE: 'the-same-cookie',
             WEBNT_CHECK: 'ok faults\nlimited threads only 500 more threads can be started'};
const end = Math.floor(Date.now() / 1000) + 60, pass = `${end}.${createHmac('sha256', 'the-same-cookie').update(String(end)).digest('hex')}`;
const start = (program, ...args) => spawn('python3', [path.join(web, program), ...args, '--port', port], {stdio: ['ignore', 'inherit', 'inherit'], env});
const setup = start('setup.py', folder, '--entry', entry, '--host-folder', host);
const ended = new Promise(r => setup.on('exit', r));
let adding;
const calls = () => fs.readFileSync(path.join(folder, 'calls'), 'utf8');
const browser = await chromium.launch();
let gateway, session;
try {
  const page = await (await browser.newContext({viewport: {width: 1280, height: 800}, locale: 'zh-CN', deviceScaleFactor: pictures ? 2 : 1})).newPage();
  page.on('pageerror', e => { throw e; });
  page.on('console', m => { if (m.type() === 'error' || m.type() === 'warning') console.log(`[page] ${m.text()}`); });
  page.setDefaultTimeout(10000);
  const picture = async name => { if (pictures) await page.screenshot({path: path.join(pictures, `${name}.png`)}); };
  for (let i = 0; i < 50 && !await fetch(url).then(r => r.ok, () => false); ++i) await new Promise(r => setTimeout(r, 100));
  assert.equal((await fetch(url + 'state')).status, 401);
  assert.equal((await fetch(url + 'install', {method: 'POST', body: '{"source":"download"}'})).status, 401);
  console.log('ok      nothing without the password');
  await page.goto(url);
  await picture('login');
  await page.fill('input[type=password]', 'a password');
  await page.click('text=进入');
  await page.waitForSelector('[data-source=local]');
  await page.waitForSelector('#check >> text=一千个线程：only 500 more');
  await picture('choose');
  assert.equal((await fetch(url + 'install', {method: 'POST', body: '{"source":"download"}', headers: {cookie: `webnt=${pass}`}})).status, 403);
  console.log('ok      nothing for the page of another site');

  // More than there is room for: what the page says when it knows, and when only the server does.
  const large = path.join(folder, 'large.iso');
  fs.writeFileSync(large, '');
  fs.truncateSync(large, 19e9);
  const room = async free => page.route('**/state', async route => {
    const answer = await route.fetch(), state = await answer.json();
    if (state.setup) state.setup.free = free;
    await route.fulfill({response: answer, json: state});
  });
  await room(3e9);
  await page.waitForTimeout(1000);
  await page.click('[data-source=image]');
  await page.setInputFiles('input[type=file]', large);
  await page.click('#install');
  await page.waitForSelector('#error >> text=需要 24.5 GB，只剩 3.0 GB');
  await picture('space');
  await page.unroute('**/state');
  console.log('ok      a file there is no room for');

  await page.click('[data-source=download]');
  await page.click('text=简体中文');  // the other language, and back
  await page.click('text=English');
  await page.waitForSelector('text=6.2 GB');
  await page.click('[data-source=download] >> text=English');
  await page.click('text=简体中文');
  await page.waitForSelector('text=6.3 GB');
  await page.waitForTimeout(2000);  // the list closes, and the state comes again
  assert(await page.locator('[data-source=download]').getByText('简体中文').first().isVisible());
  await picture('choose_download');
  await page.click('#install');
  await page.waitForSelector('text=2.4 / 6.3 GB');
  await picture('download');
  await page.reload();
  await page.waitForSelector('text=2.4 / 6.3 GB');
  fs.writeFileSync(go, '');
  await page.waitForSelector('#error >> text=any more');
  await picture('error');
  assert.match(calls(), /^download zh-CN$/m);
  console.log('ok      a download, its progress after a reload, and what went wrong');

  const iso = path.join(folder, 'windows.iso');
  fs.writeFileSync(iso, Buffer.alloc(5_000_000, 'abc'));
  await page.click('[data-source=image]');
  await page.setInputFiles('input[type=file]', iso);
  await page.click('#install');
  await page.waitForSelector('#error >> text=could not be installed');
  assert.match(calls(), /^same$/m);
  assert(!fs.existsSync(path.join(folder, 'image')));
  console.log('ok      a file from the browser');

  const asked = async answer => {
    await page.click('[data-source=local]');
    await page.click('#install');
    await page.waitForSelector('text=请在 Windows 弹出的提示中选择');
    if (answer !== 'refused') await picture('permission');
    fs.rmSync(path.join(hives, 'request'));
    fs.writeFileSync(path.join(hives, 'answer'), answer);
  };
  await asked('refused');
  await page.waitForSelector('#error >> text=没有获得授权');
  await asked('ok de-DE\r\n');
  await page.waitForSelector('text=1.9 / 3.4 GB');
  await picture('copy');
  fs.writeFileSync(go, '');
  await page.waitForSelector('text=马上就好');
  assert.match(calls(), /^local de-DE$/m);
  console.log('ok      the files of this computer');

  assert.equal(await ended, 0);

  // A Windows without the part for 32-bit programs: only that is asked for, and nothing else leads to the desktop.
  adding = start('setup.py', folder, '--entry', entry, '--host-folder', host, '--add-x86');
  const added = new Promise(r => adding.on('exit', r));
  await page.waitForSelector('text=补装 32 位程序支持');
  assert.equal(await page.locator('text=语言').count(), 0);
  await picture('x86');
  await page.click('#anew');
  await page.waitForSelector('#loss >> text=所有文件会被删除');
  await page.click('#anew');
  fs.rmSync(go, {force: true});
  fs.writeFileSync(path.join(folder, 'other'), '');
  await page.click('#install');
  await page.waitForSelector('text=0.6 / 1.2 GB');
  await picture('x86_copy');
  fs.writeFileSync(go, '');
  await page.waitForSelector('#error >> text=不是同一个版本');
  await picture('x86_other');
  await page.click('#anew');
  await page.click('[data-source=image]');
  await page.setInputFiles('input[type=file]', iso);
  await page.click('#install');
  await page.waitForSelector('#error >> text=could not be installed');
  assert.match(calls(), /image\nsame\n$/);
  await page.click('#anew');
  await page.click('[data-source=local]');
  fs.rmSync(path.join(folder, 'other'));
  await page.click('#install');
  await page.waitForSelector('text=0.6 / 1.2 GB');
  await page.reload();
  await page.waitForSelector('text=正在补装 32 位程序支持');
  fs.writeFileSync(go, '');
  await page.waitForSelector('text=马上就好');
  assert.match(calls(), /^x86 local$/m);
  assert.equal(await added, 0);
  console.log('ok      what 32-bit programs need, for a Windows that was installed without');
  session = spawn('python3', [path.join(here, 'stand_in.py'), `webnt-setup-${process.pid}`], {stdio: ['ignore', 'ignore', 'inherit']});
  await new Promise(r => setTimeout(r, 500));
  gateway = start('gateway.py', `webnt-setup-${process.pid}`);
  await page.waitForFunction(() => document.getElementById('screen')?.width === 640);
  console.log('ok      the desktop comes by itself, without the password again');
  await page.mouse.move(640, 2);
  await page.waitForTimeout(400);
  await picture('full');
} finally {
  await browser.close();
  for (const p of [setup, adding, gateway, session]) p?.kill();
  fs.rmSync(folder, {recursive: true});
}
