// The desktop over UDP (udp.py, udp.js, pntudp) with a real browser's WebRTC, in one network: that pictures, sound and keys go that way,
// also through a relay, until that has had what it may have in a month; that all of it goes on over TCP when that way ends or stands still, and that nothing is missed without it.
//   node tests/x64/desktop/udp.mjs [folder that has node_modules/playwright]
import {strict as assert} from 'node:assert';
import {spawn, execFileSync} from 'node:child_process';
import {existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {createRequire} from 'node:module';
import {networkInterfaces, tmpdir} from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {ears, hear} from './listen.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const {chromium} = createRequire(path.resolve(process.argv[2] ?? '.', 'x.js'))('playwright');
let wrong = '';
const wait = ms => new Promise(done => setTimeout(done, ms));
const until = async (what, test, seconds = 15, more) => {
  for (const end = Date.now() + seconds * 1000; Date.now() < end; await wait(50)) if (await test()) return console.log(`ok      ${what}`);
  throw new Error(typeof more === 'function' ? `${what}: ${more()}` : what);
};

const browser = await chromium.launch({args: ['--autoplay-policy=no-user-gesture-required']});
async function desktop(label, {query = '', env = {}, udp = true, dead = false}, more) {
  const name = `webnt-udp-${process.pid}-${label}`, port = 23000 + Math.floor(Math.random() * 3000), url = `http://127.0.0.1:${port}/`;
  const host = spawn('python3', [path.join(here, 'stand_in.py'), name], {stdio: ['ignore', 'ignore', 'inherit']});
  const gateway = spawn('python3', [path.join(here, '../../../web/desktop/gateway.py'), name, '--port', port],
                        {stdio: ['ignore', 'inherit', 'inherit'], env: {...process.env, WEBNT_PASSWORD: 'right & proper', WEBNT_STUN: '127.0.0.1:9', WEBNT_UDP_LOOPBACK: '1', ...env}});
  const helper = () => { try { return execFileSync('pgrep', ['-P', gateway.pid, '-x', 'pntudp']).toString().trim().split('\n').map(Number); } catch { return []; } };
  const context = await browser.newContext({viewport: {width: 640, height: 480}});
  try {
    await ears(context);
    await context.addInitScript(() => addEventListener('DOMContentLoaded', () => document.head.append(Object.assign(document.createElement('style'), {textContent: '#bar { display: none }'}))));
    const page = await context.newPage(), count = {udp: 0, tcp: 0, again: 0};
    page.on('pageerror', e => { throw e; });
    page.on('websocket', s => { if (s.url().endsWith('/session')) s.on('framereceived', ({payload}) => {
      if (payload === '@') ++count.udp;
      else if (typeof payload !== 'string') ++count.tcp;
      else if (/^#\d+$/.test(payload)) ++count.again;
    }); });
    await until(`${label}: the gateway answers`, () => fetch(url).then(r => r.ok, () => false));
    await page.goto(url + query);
    await page.fill('input[type=password]', 'right & proper');
    await Promise.all([page.waitForNavigation(), page.keyboard.press('Enter')]);
    if (query) await page.goto(url + query);
    const pixels = (x, y, w, h) => page.evaluate(a => [...document.getElementById('screen').getContext('2d').getImageData(...a).data], [x, y, w, h]);
    const corner = async down => { await page.keyboard[down ? 'down' : 'up']('F8'); await until(`${label}: ${down ? 'a key' : 'let go'}, and what it draws`, async () => String(await pixels(620, 460, 1, 1)) === (down ? '255,255,0,255' : '0,255,255,255')); };
    // What the stand-in's page(by) draws, left of the tiles with photographs, which lose a little.
    const right = async by => {
      const got = await pixels(0, 40, 192, 400);
      for (let y = 0; y < 400; ++y) for (let x = 0; x < 192; x += 7) {
        const n = y + 40 + by, dark = ((x >> 3) + n) % 5 === 0, v = dark ? Number(BigInt(n) * 2654435761n >> 8n & 0xFFFFFFn) : 0xF0F0F0, at = (y * 192 + x) * 4;
        if (got[at] !== v >> 16 || got[at + 1] !== (v >> 8 & 255) || got[at + 2] !== (v & 255)) { wrong = `at ${x},${y + 40}: ${got.slice(at, at + 3)}, not ${v.toString(16)}`; return false; }
      }
      return true;
    };
    const sounds = what => until(`${label}: ${what}`, async () => { const [l, r] = await hear(page); return l && Math.abs(l.pitch - 1000) < 10 && Math.abs(r.pitch - 3000) < 10 && l.silence < 50; });
    await until(`${label}: the picture`, async () => String(await pixels(300, 200, 1, 1).catch(() => '')) === '32,64,96,255');
    await page.mouse.click(300, 300);
    const up = () => page.evaluate(() => !!window.webntUdp);
    if (udp) await until(`${label}: a way over UDP`, up);
    else { await wait(2500); assert.equal(await up(), false, `${label}: there is no way over UDP`); assert.equal(count.udp, 0); }
    await sounds('the sound');
    await corner(true);
    await corner(false);
    await more?.({page, count, helper, up, corner, right, sounds});
    if (!udp) assert.deepEqual([count.udp, count.again, dead ? 0 : helper().length], [0, 0, 0]);
  } finally {
    await context.close();
    const left = helper();
    gateway.kill();
    host.kill();
    for (const pid of left) try { process.kill(pid); } catch {}
  }
}

// The browser's address is only told to the server by a public one: in one network the browser hides it. So the relay is on ours, not 127.0.0.1.
const relayed = async () => {
  const ip = Object.values(networkInterfaces()).flat().find(a => a.family === 'IPv4' && !a.internal)?.address, port = 29000 + Math.floor(Math.random() * 3000);
  assert.ok(ip, 'this computer has a network');
  const folder = mkdtempSync(path.join(tmpdir(), 'webnt-relay-')), file = path.join(folder, 'relayed.json'), program = path.join(here, '../../../build/linux-x64/relay');
  assert.ok(existsSync(program), 'scripts/build_udp.sh has made the relay');
  const server = spawn(program, [ip, port, 'somebody', 'secret'], {stdio: 'inherit'});
  const env = {WEBNT_STUN: `${ip}:${port}`, WEBNT_TURN: `${ip}:${port} somebody secret`, WEBNT_TURN_GB: '0.02', WEBNT_RELAYED: file, WEBNT_UDP_RELAYED: '1', WEBNT_UDP_LOOPBACK: ''};
  const count = () => JSON.parse(readFileSync(file)), month = new Date().toISOString().slice(0, 7);
  try {
    writeFileSync(file, JSON.stringify({month: '2001-01', bytes: 5e12}));  // of another month: that is over
    await desktop('relay', {env}, async ({page, count: pictures, up, corner, sounds}) => {
      await until('it goes through the relay', () => page.evaluate(() => window.webntUdp === 'relay'), 15, () => page.evaluate(() => window.webntUdp));
      await wait(1500);
      await film(page);
      await until('pictures go through the relay', () => pictures.udp > 40, 15, () => JSON.stringify(pictures));
      await until('the relay has had enough: TCP', async () => !await up(), 30);
      const {tcp} = pictures;
      await until('pictures come over TCP', () => pictures.tcp > tcp + 40);
      await corner(true);
      await corner(false);
      await sounds('the sound goes on');
    });
    assert.equal(count().month, month);
    assert.ok(count().bytes >= 0.02e9 && count().bytes < 0.04e9, `what went through is counted: ${count().bytes}`);
    await desktop('the relay after that', {env, udp: false, dead: true});
  } finally {
    server.kill();
    rmSync(folder, {recursive: true});
  }
};
const film = async page => { await page.keyboard.press('F11'); };
const cut = signal => async ({page, count, helper, up, corner, right, sounds}) => {
  await wait(1500);
  const before = {...count};
  await film(page);
  await until('pictures go over UDP', () => count.udp > before.udp + 40, 15, () => JSON.stringify([before, count, helper()]));
  assert.ok(count.tcp - before.tcp < 20, `most pictures go over UDP: ${JSON.stringify([before, count])}`);
  const [pid] = helper();
  assert.ok(pid);
  process.kill(pid, signal);
  const then = {...count}, drawn = await page.evaluate(() => +document.documentElement.dataset.pictures);
  await until(`${signal}: the page knows`, async () => !await up(), 6);
  await until(`${signal}: pictures come over TCP`, () => count.tcp > then.tcp + 40);
  assert.ok(await page.evaluate(() => +document.documentElement.dataset.pictures) > drawn + 40, 'and are drawn');
  await corner(true);
  await corner(false);
  await sounds('the sound goes on');
  console.log(`        ${signal}: ${count.again} pictures came again`);
};
// Pages one after the other, each of which moves what the last one drew: one that is missed, or drawn too late, shows.
const scrolled = async ({page, count, helper, right}) => {
  await wait(1500);
  const before = {...count}, turn = by => page.evaluate(by => send(`t page ${by}`), by);
  for (let i = 0; i < 24; ++i) {
    if (i === 12) helper().forEach(pid => process.kill(pid, 'SIGSTOP'));
    await turn(3000 + i * 37);
    await wait(60);
  }
  await until('the last page is right, after some that were lost', () => right(3000 + 23 * 37)).catch(async e => {
    throw new Error(`${e.message}: ${wrong}; ${JSON.stringify([before, count])}; ${await page.evaluate(() => JSON.stringify([came, expected, [...early.keys()], {...document.documentElement.dataset}]))}`);
  });
  assert.ok(count.udp > before.udp + 3, 'pages went over UDP');
  assert.ok(count.again, 'and some came again');
};
try {
  // Not all at once: a computer that is too busy plays no sound without gaps.
  await Promise.all([desktop('scrolls', {}, scrolled), desktop('off by the page', {query: '?udp=0', udp: false})]);
  await Promise.all([desktop('ends', {}, cut('SIGKILL')), desktop('off by the server', {env: {WEBNT_UDP: '0'}, udp: false})]);
  await desktop('stalls', {}, cut('SIGSTOP'));
  await relayed();
  console.log('PASS: the desktop over UDP, and without it');
} finally {
  await browser.close();
}
