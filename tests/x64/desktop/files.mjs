// The shared folder in the ball (web/desktop/files.py, web/ui/files.js) in a real browser: what is in it, files both ways, over TCP and UDP, whole
// after interruptions, nothing outside of the folder, and that a large file does not hold up the desktop.
//   node tests/x64/desktop/files.mjs [folder that has node_modules/playwright [folder for pictures [page or far: only that part]]]
import {strict as assert} from 'node:assert';
import {spawn} from 'node:child_process';
import {createHash, randomBytes} from 'node:crypto';
import fs from 'node:fs';
import {createRequire} from 'node:module';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url)), pictures = process.argv[3], only = process.argv[4];
const {chromium, devices} = createRequire(path.resolve(process.argv[2] ?? '.', 'x.js'))('playwright');
const name = `webnt-files-${process.pid}`, port = 20000 + process.pid % 20000, url = `http://127.0.0.1:${port}/`;
const data = fs.mkdtempSync(path.join(os.tmpdir(), 'webnt-files-')), folder = path.join(data, 'rootfs/Users/user/Downloads'), uploads = path.join(data, 'uploads');
fs.mkdirSync(folder, {recursive: true});
const wait = ms => new Promise(done => setTimeout(done, ms));
const until = async (what, test, seconds = 15) => {
  for (const end = Date.now() + seconds * 1000; Date.now() < end; await wait(50)) if (await test()) return console.log(`ok      ${what}`);
  throw new Error(what);
};
const sum = what => createHash('sha256').update(what).digest('hex');
const there = file => path.join(folder, file);
const same = (file, body) => fs.existsSync(there(file)) && fs.statSync(there(file)).size === body.length && sum(fs.readFileSync(there(file))) === sum(body);

const host = spawn('python3', [path.join(here, 'stand_in.py'), name], {stdio: ['ignore', 'ignore', 'inherit']});
let gateway;
async function serve(more = {}, ...options) {
  if (gateway) {
    const ended = new Promise(r => gateway.on('exit', r));
    gateway.kill();
    await ended;
  }
  gateway = spawn('python3', [path.join(here, '../../../web/desktop/gateway.py'), name, '--port', port, ...options], {stdio: ['ignore', 'inherit', 'inherit'],
    env: {...process.env, WEBNT_PASSWORD: 'a password', WEBNT_COOKIE: 'for this test', WEBNT_FILES: folder, WEBNT_STUN: '127.0.0.1:9', WEBNT_UDP_LOOPBACK: '1', ...more}});
  for (let i = 0; i < 100 && !await fetch(url).then(r => r.ok, () => false); ++i) await wait(100);
}
// A line of so many bytes a second each way for all connections together, 25 ms long each way, with a router's buffer of half a second.
async function line(rate) {
  const open = new Set(), pipes = [{free: 0}, {free: 0}];
  const server = net.createServer(a => {
    const b = net.connect(port, '127.0.0.1');
    open.add(a), open.add(b);
    [[a, b], [b, a]].forEach(([from, to], i) => {
      from.on('error', () => {});
      from.on('close', () => { open.delete(from); setTimeout(() => { to.end(); setTimeout(() => to.destroy(), 2000); }, Math.max(0, pipes[i].free - performance.now()) + 100); });
      from.on('data', piece => {
        const now = performance.now(), pipe = pipes[i];
        pipe.free = Math.max(pipe.free, now) + piece.length / rate * 1000;
        const late = pipe.free - now;
        setTimeout(() => { if (!to.destroyed) to.write(piece); }, late + 25);
        if (late > 500) from.pause(), setTimeout(() => from.resume(), late - 500);
      });
    });
  });
  await new Promise(done => server.listen(0, '127.0.0.1', done));
  return {url: `http://127.0.0.1:${server.address().port}/`, cut: () => open.forEach(s => s.destroy()), close: () => { server.close(); open.forEach(s => s.destroy()); }};
}

const browser = await chromium.launch({env: {...process.env, LC_ALL: 'C.UTF-8'}});  // or it does not say Chinese names
try {
  await serve();
  for (const [what, method] of [['list', 'GET'], ['get?path=a', 'GET'], ['put', 'GET'], ['udp?path=a', 'GET']])
    assert.equal((await fetch(`${url}files/${what}`, {method, headers: {'x-webnt': '1'}})).status, 401, what);
  console.log('ok      nothing without the password');

  const small = randomBytes(300000), long = '报告 "final" & 100%.txt'.replaceAll('"', '');
  fs.writeFileSync(there(long), small);
  fs.writeFileSync(there('empty.txt'), '');
  fs.writeFileSync(there('desktop.ini'), 'x');
  fs.mkdirSync(there('Photos/2026'), {recursive: true});
  fs.writeFileSync(there('Photos/2026/a.jpg'), small);
  fs.writeFileSync(path.join(data, 'secret'), 'secret');
  fs.symlinkSync(path.join(data, 'secret'), there('link'));
  fs.symlinkSync(data, there('Photos/out'));

  const login = async (options, to = url) => {
    const context = await browser.newContext({acceptDownloads: true, locale: 'zh-CN', viewport: {width: 1000, height: 760}, ...options});
    const page = await context.newPage();
    page.on('pageerror', e => { throw e; });
    page.on('console', m => { if (['error', 'warning'].includes(m.type())) console.log(`[page] ${m.text()}`); });
    await page.goto(to);
    await page.fill('input[type=password]', 'a password');
    await Promise.all([page.waitForNavigation(), page.keyboard.press('Enter')]);
    return {context, page};
  };
  const show = async (page, tap) => { tap ? await page.tap('#ball') : await page.click('#ball'); await page.locator('#share')[tap ? 'tap' : 'click'](); await page.waitForSelector('#files'); };
  const {context, page} = await login();
  const cookie = (await context.cookies()).map(c => `${c.name}=${c.value}`).join('; ');
  const ask = (what, more = {}) => fetch(`${url}files/${what}`, {...more, headers: {cookie, 'x-webnt': '1', ...more.headers}});

  const names = async at => (await (await ask(`list?path=${encodeURIComponent(at)}`)).json()).items.map(i => i.name).sort();
  assert.deepEqual(await names(''), ['Photos', 'empty.txt', long].sort());
  assert.deepEqual(await names('Photos'), ['2026']);
  for (const bad of ['..', 'Photos/../..', 'Photos/out', 'nothing', long]) assert.ok([400, 404].includes((await ask(`list?path=${encodeURIComponent(bad)}`)).status), bad);
  for (const bad of ['', '../secret', '../../../../secret', 'link', 'Photos/out/secret', 'Photos', 'Photos/2026/', '%00', 'a%00'])
    assert.ok([400, 404].includes((await ask(`get?path=${bad.includes('%') ? bad : encodeURIComponent(bad)}`)).status), `get ${bad}`);
  console.log('ok      only what is in the folder');

  const part = await ask(`get?path=${encodeURIComponent(long)}`, {headers: {range: 'bytes=1000-1999'}});
  assert.equal(part.status, 206);
  assert.equal(part.headers.get('content-range'), 'bytes 1000-1999/300000');
  assert.ok(Buffer.from(await part.arrayBuffer()).equals(small.subarray(1000, 2000)));
  assert.equal((await ask(`get?path=${encodeURIComponent(long)}`, {headers: {range: 'bytes=300000-'}})).status, 416);
  assert.equal((await ask(`get?path=${encodeURIComponent(long)}`, {headers: {range: 'bytes=5-', 'if-range': '"another"'}})).status, 200);
  console.log('ok      a part of a file');

  // What the server says when these pieces are sent, until it has said so much, or closes the connection.
  const id = 'a'.repeat(32), put = (what, pieces = [], count = 2, origin = url.slice(0, -1)) => new Promise(done => {
    const heard = [], socket = net.connect(port, '127.0.0.1');
    let came = Buffer.alloc(0), open = false;
    const over = () => { socket.destroy(); done(heard); };
    socket.write(`GET /files/put?${new URLSearchParams(what)} HTTP/1.1\r\nHost: 127.0.0.1:${port}\r\nOrigin: ${origin}\r\nCookie: ${cookie}\r\nUpgrade: websocket\r\nSec-WebSocket-Key: x\r\n\r\n`);
    socket.on('error', over).on('close', over).on('data', more => {
      came = Buffer.concat([came, more]);
      if (!open) {
        const end = came.indexOf('\r\n\r\n');
        if (end < 0) return;
        if (!came.toString('latin1').startsWith('HTTP/1.1 101')) return heard.push(came.toString('latin1').slice(9, 12)), over();
        open = true;
        came = came.subarray(end + 4);
        for (const piece of pieces) socket.write(Buffer.concat([Buffer.from([0x82, 0x80 | piece.length, 0, 0, 0, 0]), Buffer.from(piece)]));
      }
      while (came.length > 1) {
        const short = came[1] < 126, size = short ? came[1] : came.readUInt16BE(2), from = short ? 2 : 4;
        if (came.length < from + size) return;
        heard.push(came.subarray(from, from + size).toString());
        came = came.subarray(from + size);
        if (heard.length === count) return over();
      }
    });
  });
  assert.deepEqual(await put({id, name: 'a', size: 1}, [], 1, 'http://elsewhere'), ['403']);
  for (const bad of [{id: '../x', name: 'a', size: 1}, {id, name: 'a', size: 'x'}, {id, name: 'a'}]) assert.deepEqual(await put(bad, [], 1), ['no 400'], JSON.stringify(bad));
  assert.deepEqual(await put({id, name: 'a', size: 9e14}, [], 1), ['no 507']);
  assert.deepEqual(await put({id, name: 'a', size: 1, path: 'Photos/out'}, [], 1), ['no 404']);
  assert.deepEqual(await put({id: 'd'.repeat(32), name: 'a', size: 1}, ['ab']), ['at 0', 'no 400']);
  const names_to = [['../../evil.txt', '.._.._evil.txt'], ['con.txt', '_con.txt'], ['a:b?.', 'a_b_'], ['x'.repeat(300) + '.txt', 'x'.repeat(236) + '.txt']];
  for (const [i, [from, to]] of names_to.entries()) {
    assert.deepEqual(await put({id: String(i).repeat(32), name: from, size: 2}, ['ab'], 3), ['at 0', 'at 2', `name ${to}`]);
    fs.unlinkSync(there(to));
  }
  assert.deepEqual(await put({id, name: 'Halves.bin', size: 4}, ['ab']), ['at 0', 'at 2']);
  assert.ok(!fs.existsSync(there('Halves.bin')), 'half a file is not shown');
  assert.deepEqual(await put({id, name: 'Halves.bin', size: 4}, ['cd'], 3), ['at 2', 'at 4', 'name Halves.bin']);
  assert.deepEqual(await put({id, name: 'Halves.bin', size: 4}, [], 1), ['name Halves.bin']);
  assert.deepEqual(await put({id: 'b'.repeat(32), name: 'halves.BIN', size: 1}, ['z'], 3), ['at 0', 'at 1', 'name halves (1).BIN']);
  assert.equal(fs.readFileSync(there('Halves.bin'), 'latin1'), 'abcd');
  fs.rmSync(uploads, {recursive: true});
  console.log('ok      files in pieces, with names that Windows takes, and none is written over');

  const large = randomBytes(40 << 20);
  if (only !== 'far') {
    // ---- in the page ----
    await show(page);
    await page.waitForSelector('#files-list button');
    if (pictures) await page.mouse.move(5, 5), await wait(600), await page.screenshot({path: path.join(pictures, 'files.png')});
    const item = (what, on = page) => on.locator('#files-list button', {hasText: what});
    const downloaded = async (what, seconds = 20, on = page) => {
      const [file] = await Promise.all([on.waitForEvent('download', {timeout: seconds * 1000}), item(what, on).click()]);
      return {name: file.suggestedFilename(), body: fs.readFileSync(await file.path())};
    };
    const got = await downloaded('100%');
    assert.equal(got.name, long);
    assert.equal(sum(got.body), sum(small));
    await item('Photos').click();
    await item('2026').click();
    assert.equal(sum((await downloaded('a.jpg')).body), sum(small));
    await page.setInputFiles('#files input[type=file]', [{name: 'large.bin', mimeType: '', buffer: large}, {name: 'none.txt', mimeType: '', buffer: Buffer.alloc(0)}]);
    await until('two files go up, into the folder that is shown', () => same('Photos/2026/large.bin', large) && fs.existsSync(there('Photos/2026/none.txt')), 40);
    await item('large.bin').waitFor();
    assert.deepEqual(fs.readdirSync(uploads), []);

    let began = Date.now();
    assert.equal(sum((await downloaded('large.bin', 40)).body), sum(large));
    console.log(`        40 MB over TCP in ${((Date.now() - began) / 1000).toFixed(1)} s`);
    await page.click('#files-way');
    await page.getByRole('menuitemradio', {name: /^UDP/}).click();
    await wait(400);
    began = Date.now();
    const udp = await downloaded('large.bin', 40);
    console.log(`        40 MB over UDP in ${((Date.now() - began) / 1000).toFixed(1)} s`);
    assert.equal(udp.name, 'large.bin');
    assert.equal(sum(udp.body), sum(large));
    assert.ok(await page.locator('.moving', {hasText: '已下载'}).count(), 'it came over UDP');
    assert.equal(sum((await downloaded('none.txt')).body), sum(''));
    console.log('ok      over UDP');
    await page.evaluate(() => { globalThis.RTCPeerConnection = class extends RTCPeerConnection { constructor() { super(); this.addIceCandidate = async () => {}; } setRemoteDescription() { return new Promise(() => {}); } }; });
    assert.equal(sum((await downloaded('a.jpg', 40)).body), sum(small));
    await until('without a way over UDP it comes over TCP', () => page.locator('.moving', {hasText: '已改用 TCP'}).count());
    if (pictures) await page.screenshot({path: path.join(pictures, 'files-moving.png')});

    await page.evaluate(() => {
      const to = new DataTransfer();
      to.items.add(new File(['dropped'], 'dropped.txt'));
      for (const type of ['dragover', 'drop']) document.getElementById('screen').dispatchEvent(new DragEvent(type, {bubbles: true, cancelable: true, dataTransfer: to}));
    });
    await until('a file that is dropped on the page', () => same('Photos/2026/dropped.txt', Buffer.from('dropped')));
    await page.click('#files-back');
    await item('2026').waitFor();
    await page.click('#files-back');
    await item('Halves.bin').waitFor();
    let asked = 0;
    page.on('request', r => { if (r.url().includes('/files/list')) ++asked; });
    await page.keyboard.press('Escape');
    await page.waitForSelector('#files', {state: 'hidden'});
    await wait(500);
    asked = 0;
    await wait(4000);
    assert.equal(asked, 0, 'what is not shown is not asked for');
    await page.click('#ball');
    await page.waitForSelector('#files-list');
    await page.click('#files-back');
    await page.waitForSelector('#share');
    await context.close();

    // ---- a phone ----
    const phone = await login({...devices['Pixel 7']});
    await show(phone.page, true);
    await item('Photos', phone.page).waitFor();
    const box = await phone.page.locator('#files').boundingBox(), screen = phone.page.viewportSize();
    assert.ok(box.x >= 0 && box.y >= 0 && box.x + box.width <= screen.width && box.y + box.height <= screen.height, `it fits: ${JSON.stringify(box)}`);
    if (pictures) await wait(600), await phone.page.screenshot({path: path.join(pictures, 'files-phone.png')});
    await phone.context.close();
  }
  if (only !== 'page') {
    // ---- a line of 8 Mbit/s ----
    await serve({WEBNT_UDP: '0'});  // or keys go past it
    const slow = await line(1e6);
    const far = await login({}, slow.url);
    const answer = async seconds => {
      const times = [];
      for (const end = Date.now() + seconds * 1000; Date.now() < end; await wait(100)) times.push(await far.page.evaluate(() => new Promise(done => {
        const canvas = document.getElementById('screen').getContext('2d'), then = performance.now();
        window.down = !window.down;
        document.getElementById('keys').dispatchEvent(new KeyboardEvent(window.down ? 'keydown' : 'keyup', {code: 'F8', key: 'F8', bubbles: true}));
        const look = () => String(canvas.getImageData(620, 460, 1, 1).data) === (window.down ? '255,255,0,255' : '0,255,255,255') || performance.now() - then > 8000 ? done(performance.now() - then) : setTimeout(look, 4);
        look();
      })));
      times.sort((a, b) => a - b);
      return {median: times[times.length >> 1], slow: times[Math.floor(times.length * 0.9)]};
    };
    await far.page.click('#screen', {position: {x: 300, y: 300}});
    await until('all of the page has come', async () => (await answer(1)).slow < 150, 30);
    const calm = await answer(3), say = (what, t) => console.log(`        ${what}: a key is answered after ${t.median.toFixed(0)} ms, the slowest tenth after ${t.slow.toFixed(0)}`);
    say('nothing else', calm);
    fs.writeFileSync(there('film.bin'), large.subarray(0, 16 << 20));
    const bytes = async (get, seconds) => { const before = get(); const t = await answer(seconds); return {...t, rate: (get() - before) / seconds}; };
    const watched = await (async () => {
      let came = 0;
      const stop = new AbortController(), reading = fetch(`${slow.url}files/get?path=film.bin`, {headers: {cookie}, signal: stop.signal}).then(async r => { for await (const p of r.body) came += p.length; }).catch(() => {});
      await wait(2500);
      const t = await bytes(() => came, 8);
      stop.abort();
      await reading;
      return t;
    })();
    say(`a download, ${(watched.rate / 1e6).toFixed(2)} MB/s of 1`, watched);
    assert.ok(watched.rate > 0.4e6, 'a download uses what is there');
    assert.ok(watched.median < calm.median + 200, 'and the desktop hardly notices');

    await show(far.page);
    const film = large.subarray(0, 20 << 20);
    await far.page.setInputFiles('#files input[type=file]', [{name: 'up.bin', mimeType: '', buffer: film}]);
    await far.page.mouse.click(300, 300);  // closes it
    await wait(2500);
    const partly = () => fs.readdirSync(uploads).reduce((n, f) => n + fs.statSync(path.join(uploads, f)).size, 0);
    const upward = await bytes(partly, 6);
    say(`an upload, ${(upward.rate / 1e6).toFixed(2)} MB/s of 1`, upward);
    assert.ok(upward.rate > 0.3e6, 'an upload uses what is there');
    assert.ok(upward.median < calm.median + 250, 'and the desktop hardly notices');
    await far.page.evaluate(() => { window.before = true; });
    slow.cut();
    await until('the line was cut: the page waits for the upload', () => far.page.locator('#turn-on').isVisible());
    await until('which goes on where it was, and is whole', () => same('up.bin', film), 40);
    await until('then the page connects again', () => far.page.evaluate(() => !window.before).catch(() => false));
    await far.context.close();
    slow.close();
  }
  fs.mkdirSync(uploads, {recursive: true});
  fs.writeFileSync(path.join(uploads, 'c'.repeat(32)), 'of a visitor');
  await serve({}, '--public', '100');
  await until('nothing of a visitor stays in a public desktop', () => !fs.existsSync(uploads));
} finally {
  await browser.close();
  gateway?.kill();
  host.kill();
  fs.rmSync(data, {recursive: true, force: true});
}
