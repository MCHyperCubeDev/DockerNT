// A page goes with the finger before the session has done it: the gateway and its page in a real browser, against stand_in.py, which
// scrolls half a second late.
//   node tests/x64/desktop/finger.mjs [folder that has node_modules/playwright]
import {spawn} from 'node:child_process';
import {createRequire} from 'node:module';
import {strict as assert} from 'node:assert';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const {chromium} = createRequire(path.resolve(process.argv[2] ?? '.', 'x.js'))('playwright');
const name = `webnt-finger-${process.pid}`, port = 20000 + process.pid % 20000, url = `http://127.0.0.1:${port}/`;
const host = spawn('python3', [path.join(here, 'stand_in.py'), name], {stdio: ['ignore', 'ignore', 'inherit']});
const gateway = spawn('python3', [path.join(here, '../../../web/desktop/gateway.py'), name, '--port', port],
                      {stdio: ['ignore', 'inherit', 'inherit'], env: {...process.env, WEBNT_PASSWORD: 'right & proper', WEBNT_COOKIE: 'for this test'}});
const browser = await chromium.launch();
try {
  for (let i = 0; i < 50 && !await fetch(url).then(r => r.ok, () => false); ++i) await new Promise(r => setTimeout(r, 100));
  const context = await browser.newContext({viewport: {width: 640, height: 480}, hasTouch: true});
  const page = await context.newPage();
  page.on('pageerror', e => { throw e; });
  await page.goto(url);
  await page.fill('input[type=password]', 'right & proper');
  await page.keyboard.press('Enter');
  await page.waitForSelector('#screen', {state: 'attached'});
  await page.waitForTimeout(1500);
  // Which row of the page is at the top: what is seen, and what the session has sent. The colours say it.
  await page.evaluate(() => {
    const rows = new Map(Array.from({length: 6000}, (_, n) => [Number(BigInt(n) * 2654435761n >> 8n & 0xFFFFFFn), n]));
    const top = (canvas, from) => {
      const votes = new Map(), {data, width, height} = canvas.getContext('2d').getImageData(0, 0, 60, canvas.height);
      for (let y = 0; y < height; ++y) for (let x = 4; x < 44; x += 8) {
        const i = (y * width + x) * 4, n = rows.get(data[i] << 16 | data[i + 1] << 8 | data[i + 2]);
        if (n !== undefined) votes.set(n - y - from, (votes.get(n - y - from) ?? 0) + 1);
      }
      return [...votes].reduce((a, b) => b[1] > a[1] ? b : a, [NaN, 0])[0];
    };
    window.seen = () => {
      const over = document.querySelector('#scrolled canvas'), sent = top(document.getElementById('screen'), 0);
      return [over ? top(over, Math.round(parseFloat(over.style.top))) : sent, sent];
    };
    window.film = [];
    window.places = new Set();  // where what is moved was from left to right
    (function look() { film.push([performance.now(), ...seen()]); const o = document.querySelector('#scrolled canvas'); if (o) places.add(`${Math.round(parseFloat(o.style.left))} ${Math.round(parseFloat(o.style.left)) + o.width}`); setTimeout(() => requestAnimationFrame(look), 40); })();
  });
  const hand = await context.newCDPSession(page), wait = ms => page.waitForTimeout(ms);
  const touch = (type, y) => hand.send('Input.dispatchTouchEvent', {type, touchPoints: y === undefined ? [] : [{id: 1, x: 300, y, radiusX: 5, radiusY: 6, force: 0.5}]});
  const swipe = async (from, to, rests, steps = 12) => {
    await page.evaluate(() => { film.length = 0; });
    await touch('touchStart', from);
    for (let i = 1; i <= steps; ++i) await touch('touchMove', from + (to - from) * i / steps), await wait(10);
    if (rests) await wait(150);
    await touch('touchEnd');
    return page.evaluate(() => performance.now());
  };
  const film = () => page.evaluate(() => film);
  // What is seen and what the session has sent have to become the same; how soon depends on the computer.
  const settled = async () => {
    for (let i = 0; i < 50; ++i, await wait(100)) {
      const all = await film(), last = all.slice(-6);
      if (last.length === 6 && last.every(f => f[1] === f[2] && f[2] === last[0][2])) return;
    }
    throw new Error(`it stays different: ${(await film()).at(-1)}`);
  };
  for (const [text, what] of [['finger', 'a program that knows the wheel'], ['own finger', 'a program that knows fingers']]) {
    await page.evaluate(text => document.getElementById('keys').focus(), text);
    await page.keyboard.insertText(text);
    await wait(1000);
    const [, first] = await page.evaluate(() => seen());
    assert.equal(first, 2000, what);
    await swipe(400, 250, true);
    await wait(1500), await settled();
    const start = (await film()).at(-1);
    assert.ok(start[1] > 2100 && start[1] === start[2], `the first time, ${start}`);
    // Now it is known: it is there half a second before the session has done it.
    const up = await swipe(400, 250, true);
    await wait(200);
    const early = (await film()).at(-1);
    await wait(1500), await settled();
    const all = await film(), end = all.at(-1);
    console.log(`${what}: from ${start[1]}, when the finger went ${early[1]} (the session's ${early[2]}), at last ${end[1]}`);
    assert.ok(Math.abs(early[1] - end[1]) <= 8, 'it is there with the finger');
    assert.ok(end[1] === end[2] && end[1] - start[1] > 100);
    const back = film => Math.max(0, ...film.slice(1).map((f, i) => film[i][1] - f[1]));
    assert.ok(back(all) <= 20, `it goes back by ${back(all)}`);
    // Thrown, it rolls on at once. How a program that does that by itself does it has to be learnt.
    if (text === 'own finger') await swipe(400, 300, false, 6), await wait(3000), await settled(), await wait(600);
    const before = (await film()).at(-1), let_go = await swipe(400, 300, false, 6);
    await wait(2000), await settled();
    const rolled = await film(), last = rolled.at(-1), at = ms => rolled.findLast(f => f[0] < let_go + ms);
    console.log(`thrown: from ${before[1]}, 60 ms after that ${at(60)[1]}, 300 ms ${at(300)[1]} (the session's ${at(300)[2]}), at last ${last[1]}; back by ${back(rolled)}`);
    assert.ok(at(300)[1] - at(0)[1] > (last[1] - at(0)[1]) * 0.3, 'it rolls on before the session does');
    assert.ok(back(rolled) <= 20, `it goes back by ${back(rolled)}`);
    assert.equal(last[1], last[2]);
    // Another touch holds it.
    await swipe(300, 400, false, 6);
    await wait(150);
    await page.evaluate(() => { window.asked = 0; const now = socket.send.bind(socket); socket.send = line => { asked += line.startsWith('e '); now(line); }; });
    await touch('touchStart', 300);
    await wait(60);
    const held = (await film()).at(-1)[1];
    await wait(350);
    assert.ok(await page.evaluate(() => { delete socket.send; return asked; }), 'the server is asked at once how far it is');
    assert.ok(Math.abs((await film()).at(-1)[1] - held) <= 25, 'a touch stops it');
    await touch('touchEnd');
    await settled();
    assert.equal(await page.evaluate(() => document.querySelectorAll('#scrolled canvas').length), 0);
    const places = await page.evaluate(() => [...window.places]);
    console.log(`it moved from ${places.join(', from ')} (the page is from 9 to 607)`);
    assert.ok(places.length && places.every(p => { const [l, r] = p.split(' ').map(Number); return l >= 9 && l < 24 && r > 590 && r < 616; }), 'all of the page moves, and only that');
  }
  console.log('PASS: a page goes with the finger before the session has done it');
} finally {
  await browser.close();
  gateway.kill();
  host.kill();
}
