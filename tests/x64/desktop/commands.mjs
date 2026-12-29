// What programs draw, sent as commands: whatever the session says, right, wrong or senseless, the browser has the same pixels as it does.
//   node tests/x64/desktop/commands.mjs [folder that has node_modules/playwright [SEED]]
import {spawn} from 'node:child_process';
import {createRequire} from 'node:module';
import {strict as assert} from 'node:assert';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url)), seed = process.argv[3] ?? String(Date.now() % 100000);
const {chromium} = createRequire(path.resolve(process.argv[2] ?? '.', 'x.js'))('playwright');
const base = 20000 + process.pid % 20000;
console.log(`seed ${seed}`);
const browser = await chromium.launch();

async function desktop(what, port, commands, poor, go) {
  const name = `webnt-commands-${process.pid}-${port}`, url = `http://127.0.0.1:${port}/`;
  const host = spawn('python3', [path.join(here, 'commands_stand_in.py'), name, seed], {stdio: ['pipe', 'pipe', 'inherit']});
  // Photographs are never exact, and come when the browser answers late, as it does where much runs at a time: here there are none.
  const gateway = spawn('python3', ['-c', 'import asyncio, sys; sys.path.insert(0, sys.argv.pop(1)); import gateway; gateway.Line.quality = lambda line: 0; asyncio.run(gateway.main())',
                                    path.join(here, '../../../web/desktop'), name, '--port', port],
                        {stdio: ['ignore', 'ignore', 'inherit'], env: {...process.env, WEBNT_UDP: '0', WEBNT_COMMANDS: commands, WEBNT_PASSWORD: 'a password', WEBNT_COOKIE: 'for this test'}});
  let said = '', bytes = 0, wide = 640, high = 480;
  host.stdout.on('data', d => said += d);
  const until = async (why, test) => {
    for (let i = 0; i < 1200; ++i) {
      if (await test()) return;
      await new Promise(r => setTimeout(r, 25));
    }
    throw new Error(`${what}, seed ${seed}: ${why}`);
  };
  try {
    await until('no gateway', () => fetch(url).then(r => r.ok, () => false));
    const context = await browser.newContext({viewport: {width: 640, height: 480}});
    if (poor) await context.addInitScript(poor);
    const page = await context.newPage();
    let wrong = null;
    page.on('pageerror', e => { wrong = e; });
    page.on('websocket', s => s.url().endsWith('/session') && s.on('framereceived', ({payload}) => { if (typeof payload !== 'string') bytes += payload.length; }));
    await page.goto(url);
    await page.fill('input[type=password]', 'a password');
    await page.keyboard.press('Enter');
    let frame;
    const same = async why => {
      const now = Buffer.alloc(wide * high * 4);
      fs.readSync(frame, now, 0, now.length, 4096);
      for (let i = 0; i < now.length; i += 4) [now[i], now[i + 2], now[i + 3]] = [now[i + 2], now[i], 255];
      const all = now.toString('base64');
      let last;
      await until(why, async () => {
        if (wrong) throw wrong;
        last = await page.evaluate(([w, h, all]) => {
          const c = document.getElementById('screen');
          if (c?.width !== w || c.height !== h) return 'another size';
          const has = c.getContext('2d').getImageData(0, 0, w, h).data, to = atob(all);
          let n = 0, first = '';
          for (let i = 0; i < has.length; ++i)
            if (has[i] !== to.charCodeAt(i) && !n++) first = `${i / 4 % w | 0}, ${i / 4 / w | 0}: ${has[i]}, not ${to.charCodeAt(i)}`;
          return n ? `${n} differ, first ${first}` : '';
        }, [wide, high, all]);
        return !last;
      }).catch(e => { throw new Error(`${e.message}: ${last}`); });
    };
    const order = async (one, why = one) => {
      const before = said.length, had = bytes;
      host.stdin.write(`${one}\n`);
      await until('the stand-in is silent', () => /done \d+\n/.test(said.slice(before)));
      frame ??= fs.openSync(`/proc/${host.pid}/fd/${/done (\d+)/.exec(said)[1]}`, 'r');
      if (one.startsWith('size')) [wide, high] = one.split(' ').slice(1).map(Number);
      await same(why);
      return bytes - had;
    };
    await page.waitForFunction(() => document.getElementById('screen')?.width === 640);
    await go({page, order, asked: () => said.split('asked').length - 1, count: () => page.evaluate(() => Number(document.documentElement.dataset.commands ?? 0))});
    await context.close();
    console.log(`ok      ${what}`);
  } finally {
    host.kill();
    gateway.kill();
  }
}

// A browser whose canvas is empty where another one, or itself, was painted onto it, as in gateway.mjs.
const poor = () => {
  const right = CanvasRenderingContext2D.prototype.drawImage;
  CanvasRenderingContext2D.prototype.drawImage = function (from, ...where) {
    if (this.canvas.id !== 'screen' || !(from instanceof HTMLCanvasElement)) return right.call(this, from, ...where);
    this.clearRect(...where.slice(-4));
  };
};
const steps = [...Array(4).fill('text'), ...Array(4).fill('scroll'), ...Array(3).fill('sideways')], sizes = {};
const measure = which => async ({order, count}) => {
  for (const one of steps) (sizes[one] ??= {on: 0, off: 0})[which] += await order(one);
  assert.equal(await count() > 0, which === 'on', 'commands');
};
const random = async ({order, asked, count}) => {
  for (let i = 0; i < 40; ++i) await order(i % 2 ? 'wrong' : 'right', `step ${i}`);
  const before = asked();
  assert.ok(before >= 1);
  await order('text');
  await order('flood');
  await order('right', 'after more than there is room for');
  assert.ok(asked() > before, 'the characters are not asked for again');
  await order('size 1000 730');
  for (let i = 0; i < 15; ++i) await order(i % 2 ? 'wrong' : 'right', `step ${i} in another size`);
  assert.ok(await count() > 20, `only ${await count()} commands`);
};
try {
  const all = await Promise.allSettled([
    desktop('text, scrolled and moved sideways', base, '1', null, measure('on')),
    desktop('the same without commands', base + 1, '0', null, measure('off')),
    desktop('anything at all', base + 2, '1', null, random),
    desktop('anything in a poor browser', base + 3, '1', poor, random),
  ]);
  for (const one of all) if (one.status === 'rejected') console.log(`FAILED  ${one.reason.stack}`), process.exitCode = 1;
  if (!process.exitCode) {
    console.log(sizes);
    for (const one of ['text', 'sideways']) assert.ok(sizes[one].on < sizes[one].off, one);
    console.log('PASS: commands');
  }
} finally {
  await browser.close();
}
