// The desktop over UDP (udp.py, udp.js, pntudp) with a real browser's WebRTC, in one network: that sound and keys go that way,
// each by a way of its own, also through a relay, until that has had what it may have in a month; that all of it goes on over TCP when that way ends or stands still, and that nothing is missed without it. Pictures
// and what programs draw go that way where the user has chosen it: all of it arrives, in its order, also what is lost there.
//   node tests/x64/desktop/udp.mjs [folder that has node_modules/playwright]
import {strict as assert} from 'node:assert';
import {spawn, execFileSync} from 'node:child_process';
import {existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {createRequire} from 'node:module';
import net from 'node:net';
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
  throw new Error(typeof more === 'function' ? `${what}: ${await more()}` : what);
};

const browser = await chromium.launch({args: ['--autoplay-policy=no-user-gesture-required', '--disable-features=LocalNetworkAccessChecks']});
async function desktop(label, {query = '', env = {}, udp = true, dead = false, through, pictures = 'auto', gpu}, more) {
  const name = `webnt-udp-${process.pid}-${label}`, port = 23000 + Math.floor(Math.random() * 3000), way = await through?.(port), url = `http://127.0.0.1:${way?.port ?? port}/`;
  const host = spawn('python3', [path.join(here, 'stand_in.py'), name], {stdio: ['ignore', 'ignore', 'inherit']});
  const gateway = spawn('python3', [path.join(here, '../../../web/desktop/gateway.py'), name, '--port', port],
                        {stdio: ['ignore', 'inherit', 'inherit'], env: {...process.env, WEBNT_PASSWORD: 'right & proper', WEBNT_STUN: '127.0.0.1:9', WEBNT_UDP_LOOPBACK: '1', ...env}});
  const helper = () => { try { return execFileSync('pgrep', ['-P', gateway.pid, '-x', 'pntudp']).toString().trim().split('\n').map(Number); } catch { return []; } };
  const context = await browser.newContext({viewport: {width: 640, height: 480}});
  try {
    await ears(context);
    await context.addInitScript(() => addEventListener('DOMContentLoaded', () => document.head.append(Object.assign(document.createElement('style'), {textContent: '#bar { display: none }'}))));
    await context.addInitScript(way => { try { localStorage.getItem('dockernt-way-pictures') ?? localStorage.setItem('dockernt-way-pictures', way); } catch {} }, pictures);
    if (gpu) await context.addInitScript(() => {
      Object.defineProperty(navigator, 'gpu', {value: {requestAdapter: async () => ({info: {}})}});
      const old = window.Worker;
      window.heardOf = [];
      window.Worker = class extends old { constructor(...a) { super(...a); this.addEventListener('message', ({data}) => (data.program !== undefined || data.wrong !== undefined) && heardOf.push(data)); } };
    });
    if (gpu) await context.route('**/gpu.js*', r => r.fulfill({contentType: 'text/javascript', body: gpu}));
    const page = await context.newPage(), count = {tcp: 0};
    page.on('pageerror', e => { throw e; });
    page.on('websocket', s => { if (s.url().endsWith('/session')) s.on('framereceived', ({payload}) => {
      if (typeof payload !== 'string') ++count.tcp;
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
    const up = () => page.evaluate(() => !!webntWays.input.now && !!webntWays.sound.now), none = () => page.evaluate(() => !webntWays.input.now && !webntWays.sound.now);
    const ways = () => page.evaluate(() => JSON.stringify(webntWays)).catch(String);
    if (udp) await until(`${label}: a way over UDP`, up, 15, ways);
    else { await wait(2500); assert.ok(await none(), `${label}: there is no way over UDP`); }
    await sounds('the sound');
    await corner(true);
    await corner(false);
    await more?.({page, count, helper, up, none, corner, right, sounds, way, name});
    if (!udp) assert.equal(dead ? 0 : helper().length, 0);
  } finally {
    await context.close();
    way?.close();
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
  const env = {WEBNT_STUN: `${ip}:${port}`, WEBNT_TURN: `${ip}:${port} somebody secret`, WEBNT_TURN_GB: '0.0002', WEBNT_RELAYED: file, WEBNT_UDP_RELAYED: '1', WEBNT_UDP_LOOPBACK: ''};
  const count = () => JSON.parse(readFileSync(file)), month = new Date().toISOString().slice(0, 7);
  try {
    writeFileSync(file, JSON.stringify({month: '2001-01', bytes: 5e12}));  // of another month: that is over
    await desktop('relay', {env}, async ({page, none, corner, sounds}) => {
      await until('it goes through the relay', () => page.evaluate(() => webntWays.input.now === 'relay' && webntWays.sound.now === 'relay'));
      await until('the relay has had enough: TCP', none, 40);
      await corner(true);
      await corner(false);
      await sounds('the sound goes on');
    });
    assert.equal(count().month, month);
    assert.ok(count().bytes >= 0.2e6 && count().bytes < 0.6e6, `what went through is counted: ${count().bytes}`);
    await desktop('the relay after that', {env, udp: false, dead: true});
    // The user chooses, in the ball: for sound and for input, each by itself.
    await desktop('the choice', {env: {...env, WEBNT_TURN_GB: '1', WEBNT_UDP_RELAYED: '', WEBNT_UDP_LOOPBACK: '1'}}, async ({page, helper, corner, sounds}) => {
      const choose = async (what, name) => {
        if (!await page.locator('#panel').isVisible()) await page.click('#ball');
        await page.click(`#ways-${what}`);
        await page.getByRole('menuitemradio', {name, exact: true}).click();
      };
      const relayed = /UDP, relayed|UDP 中转/, direct = /UDP, direct|UDP 直连/, tcp = /^TCP$/;
      const is = (sound, input) => until(`sound: ${sound || 'TCP'}, input: ${input || 'TCP'}`, () => page.evaluate(want => webntWays.sound.now === want[0] && webntWays.input.now === want[1], [sound, input]), 15, () => page.evaluate(() => JSON.stringify(webntWays)));
      let sound = 'direct', input = 'direct';
      for (const [what, name, way] of [['sound', relayed, 'relay'], ['input', tcp, ''], ['sound', direct, 'direct'], ['sound', tcp, ''], ['input', relayed, 'relay'], ['input', direct, 'direct'], ['sound', relayed, 'relay']]) {
        await choose(what, name);
        if (what === 'sound') sound = way; else input = way;
        await is(sound, input);
        await until('as many programs for UDP as there are ways', () => helper().length === !!sound + !!input + 1);  // and one for pictures
        await wait(1000);
        await is(sound, input);
        if (process.env.SHOT) await page.screenshot({path: `${process.env.SHOT}-${sound}-${input}.png`});
      }
      const facts = async () => [await page.textContent('#voice'), await page.textContent('#way')].map(s => s.trim()).join();
      await until('the ball says both', async () => /^UDP.+,UDP$/.test(await facts()));
      await page.mouse.click(100, 200);  // closes what the ball has opened
      await sounds('the sound goes on');
      await corner(true);
      await corner(false);
      await page.reload();
      await is('relay', 'direct');
    });
  } finally {
    server.kill();
    rmSync(folder, {recursive: true});
  }
};
// A network that is 50 ms away, whose TCP connections can all stop without a word, while UDP goes on: that does not come through here.
const far = async to => {
  const open = new Set();
  const server = net.createServer(here => {
    const there = net.connect(to, '127.0.0.1'), one = {asked: '', stopped: false};
    open.add(one);
    for (const [from, into] of [[here, there], [there, here]]) {
      from.on('data', data => {
        if (from === here && !one.asked) one.asked = data.toString('latin1').split(' ')[1];
        setTimeout(() => { if (!one.stopped && !into.destroyed) into.write(data); }, 25);
      });
      from.on('error', () => {});
      from.on('close', () => { if (!one.stopped) setTimeout(() => into.destroy(), 30); open.delete(one); });
    }
  });
  await new Promise(done => server.listen(0, '127.0.0.1', done));
  return {port: server.address().port, close: () => server.close(), asked: () => [...open].map(one => one.asked), stop: () => open.forEach(one => { one.stopped = true; })};
};
const stopped = async ({page, up, corner, way}) => {
  await until('there is a second connection over TCP, too', () => way.asked().some(a => a.startsWith('/twin/')));
  assert.ok(await up());
  await page.evaluate(() => { window.before = true; });
  way.stop();
  await until('TCP has stopped, UDP has not: the page connects again', () => page.evaluate(() => !window.before && !!webntWays.input.now).catch(() => false), 30);
  await corner(true);
  await corner(false);
};
// All seems well over UDP, but no sound gets through there: it has to be heard all the same.
const mute = async ({page, up, sounds}) => {
  await page.evaluate(() => {
    const post = voice.postMessage.bind(voice);
    window.dropped = 0;
    voice.postMessage = (data, ...more) => data.sound ? void ++dropped : post(data, ...more);
  });
  await until('sound over UDP is lost', () => page.evaluate(() => dropped > 50));
  await wait(1500);
  assert.ok(await up());
  for (let i = 0; i < 5; ++i, await wait(300)) await sounds('the sound is there');
  await until('the page says that it is TCP', () => page.evaluate(() => webntWays.sound.late));
};
const over_udp = page => page.evaluate(() => !!webntWays.pictures.now && !webntWays.pictures.late);
// The same with the pictures over UDP: stopped in the middle, what had not arrived comes over TCP.
const pictures = async ({page, helper, right, corner}) => {
  await until('pictures go over UDP', () => over_udp(page));
  const there = await page.evaluate(() => { 
    const take = Pieces.prototype.piece;
    window.tally = {pieces: 0, over: 0, instead: 0};
    Pieces.prototype.piece = function (data) { ++tally.pieces; if (Math.random() > 0.04) take.call(this, data); };
    // What is large: a mark for each that goes over UDP, or the whole of it.
    socket.addEventListener('message', ({data}) => { if (data === '@') ++tally.over; else if (data.byteLength > 4096) ++tally.instead; });
    return performance.now();
  });
  assert.ok(there);
  for (let i = 0; i < 24; ++i) {
    await page.evaluate(by => send(`t page ${by}`), 3000 + i * 37);
    await wait(60);
  }
  await until('the last page is right, though 4 % are lost', () => right(3000 + 23 * 37)).catch(e => { throw new Error(`${e.message}: ${wrong}`); });
  const came = await page.evaluate(() => tally);
  assert.ok(came.pieces > came.over && came.over > came.instead * 2, `they came over UDP: ${JSON.stringify(came)}`);
  for (let i = 0; i < 24; ++i) {
    if (i === 12) helper().forEach(pid => process.kill(pid, 'SIGSTOP'));
    await page.evaluate(by => send(`t page ${by}`), 9000 + i * 37);
    await wait(60);
  }
  await until('the last page is right, though the way over UDP stopped meanwhile', () => right(9000 + 23 * 37)).catch(e => { throw new Error(`${e.message}: ${wrong}`); });
  helper().forEach(pid => process.kill(pid, 'SIGCONT'));
  await corner(true);
  await corner(false);
  await until('pictures go over UDP again', () => over_udp(page), 40);
  await film(page);
  await wait(1500);
  const rate = await speed(page);
  console.log(`        ${rate.toFixed(1)} pictures a second over UDP`);
  assert.ok(rate > 25);
};
// What a program draws, from something that is like pntgpu, to a worker with what gpu.js puts the messages in order with.
const worker = `${readFileSync(path.join(here, '../../../web/desktop/gpu.js'), 'utf8').match(/^class Loose \{.*?^\}/ms)[0]}
const said = [], took = {socket: 0, udp: 0};
let next = 0, socket, opened;
const give = m => {
  const all = new Uint8Array(m), [number] = new Uint32Array(m, 0, 1);
  if (number !== next++ || all.subarray(4).some((v, i) => v !== (number * 7 + (i >> 5) & 255))) self.postMessage({wrong: number});
  if (number % 50 === 0) self.postMessage({program: number, ...took});
};
const loose = new Loose(give);
self.onmessage = ({data}) => {
  if (data.part) ++took.udp, loose.take(data.part);
  if (data.loose) opened.then(() => socket.send('loose'));
  if (!data.address) return;
  socket = new WebSocket(data.address);
  socket.binaryType = 'arraybuffer';
  opened = new Promise(done => { socket.onopen = done; });
  socket.onmessage = ({data}) => Loose.is(data) ? (++took.socket, loose.take(data)) : give(data);
};`;
const program = async ({page, helper, name}) => {
  const other = spawn('python3', [path.join(here, 'program.py'), name], {stdio: 'inherit'});
  try {
    const last = () => page.evaluate(() => heardOf.filter(p => p.program !== undefined).at(-1) ?? {program: -1, udp: 0, socket: 0});
    await until('a program draws, over UDP', async () => (await last()).udp > 100, 20, async () => JSON.stringify(await last()));
    const [before] = [await last()];
    helper().forEach(pid => process.kill(pid, 'SIGSTOP'));
    await until('it goes on over TCP', async () => (await last()).program > before.program + 300, 20, async () => JSON.stringify(await last()));
    helper().forEach(pid => process.kill(pid, 'SIGCONT'));
    const then = (await last()).udp;
    await until('and over UDP again', async () => (await last()).udp > then + 100, 40, async () => JSON.stringify(await last()));
    assert.deepEqual(await page.evaluate(() => heardOf.filter(p => p.wrong !== undefined)), [], 'all of it in its order');
  } finally {
    other.kill();
  }
};
const film = async page => { await page.keyboard.press('F11'); };
const drawn = page => page.evaluate(() => +document.documentElement.dataset.pictures);
const speed = async page => {
  const before = await drawn(page), then = Date.now();
  await wait(4000);
  return (await drawn(page) - before) * 1000 / (Date.now() - then);
};
const cut = signal => async ({page, helper, none, corner, sounds}) => {
  await film(page);
  await wait(1500);
  const with_udp = await speed(page), pids = helper();
  assert.equal(pids.length, 3);
  pids.forEach(pid => process.kill(pid, signal));
  await until(`${signal}: the page knows`, none, 6);
  const without = await speed(page);
  console.log(`        ${signal}: ${with_udp.toFixed(1)} pictures a second with UDP, ${without.toFixed(1)} without`);
  assert.ok(with_udp > 10 && without > 10 && with_udp > without * 0.6, 'pictures are as fast with a way over UDP as without one');
  await corner(true);
  await corner(false);
  await sounds('the sound goes on');
};
// Pages one after the other, each of which moves what the last one drew: one that is missed, or drawn too late, shows.
const scrolled = async ({page, helper, right}) => {
  for (let i = 0; i < 24; ++i) {
    if (i === 12) helper().forEach(pid => process.kill(pid, 'SIGSTOP'));
    await page.evaluate(by => send(`t page ${by}`), 3000 + i * 37);
    await wait(60);
  }
  await until('the last page is right, though the way over UDP stopped meanwhile', () => right(3000 + 23 * 37)).catch(e => { throw new Error(`${e.message}: ${wrong}`); });
};
try {
  // Not all at once: a computer that is too busy plays no sound without gaps.
  await Promise.all([desktop('scrolls', {}, scrolled), desktop('off by the page', {query: '?udp=0', udp: false})]);
  await Promise.all([desktop('ends', {}, cut('SIGKILL')), desktop('off by the server', {env: {WEBNT_UDP: '0'}, udp: false})]);
  await desktop('stalls', {}, cut('SIGSTOP'));
  await desktop('mute', {}, mute);
  await desktop('pictures', {pictures: 'direct'}, pictures);
  await desktop('a program', {pictures: 'direct', gpu: worker}, program);
  await desktop('TCP stops', {through: far}, stopped);
  await relayed();
  console.log('PASS: the desktop over UDP, and without it');
} finally {
  await browser.close();
}
