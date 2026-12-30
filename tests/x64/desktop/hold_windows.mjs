// Programs on a real Windows that turn a view by the mouse: tests/guest/src/turns.cpp, which puts the pointer back all the time, and a
// page in Chrome that locks it, as games in a browser do. Both have to hear exactly how far it went.
//   WEBNT_PASSWORD=... node tests/x64/desktop/hold_windows.mjs URL FOLDER TOOLS SESSION      after scripts/test_x64_chrome.sh
import {execFileSync} from 'node:child_process';
import {createRequire} from 'node:module';
import http from 'node:http';
import path from 'node:path';

const [url, out, tools, session] = process.argv.slice(2);
const {chromium} = createRequire(path.resolve(tools, 'x.js'))('playwright');
const run = (...program) => execFileSync('python3', ['-c', `import socket, sys
s = socket.socket(socket.AF_UNIX)
s.connect('\\0' + sys.argv[1])
s.sendall('\\t'.join(['r', *sys.argv[2:]]).encode() + b'\\n')`, session, ...program]);
const game = `<!doctype html><title>turns free 0,0 leaps 0</title><body style="margin:0;height:100vh;background:#8c8"><script>
let x = 0, y = 0, leaps = 0;
const say = () => { document.title = 'turns ' + (document.pointerLockElement ? 'holds' : 'free') + ' ' + x + ',' + y + ' leaps ' + leaps; };
document.body.onclick = () => document.body.requestPointerLock();
document.onpointerlockchange = say;
document.onmousemove = e => {
  if (!document.pointerLockElement) return;
  x += e.movementX, y += e.movementY, leaps += Math.abs(e.movementX) > 150 || Math.abs(e.movementY) > 150;
  say();
};
</script>`;
const server = http.createServer((_, answer) => answer.setHeader('Content-Type', 'text/html').end(game)).listen(8097, '127.0.0.1');
const browser = await chromium.launch();
let failed = 0;
try {
  const page = await (await browser.newContext({viewport: {width: 1280, height: 800}, ignoreHTTPSErrors: true})).newPage();
  page.on('pageerror', e => { failed = 1; console.log(`FAIL  ${e}`); });
  await page.goto(url);
  await page.fill('input[type=password]', process.env.WEBNT_PASSWORD);
  await page.keyboard.press('Enter');
  await page.waitForFunction(() => window.webntShell && Number(document.documentElement.dataset.pictures) > 0, null, {timeout: 60000});
  const title = () => page.evaluate(() => webntShell.windows.flat().find(t => typeof t === 'string' && t.startsWith('turns')) ?? '');
  const until = async (what, test, seconds = 20) => {
    let last;
    for (const began = Date.now(); Date.now() - began < seconds * 1000; await page.waitForTimeout(200)) if (test(last = await title())) return console.log(`PASS  ${what}: ${last}`);
    await page.screenshot({path: path.join(out, 'hold.png')});
    throw new Error(`${what}: "${last}", the page ${await page.evaluate(() => `holds ${document.documentElement.dataset.holds}, locked ${!!document.pointerLockElement}`)}`);
  };
  const locked = on => page.waitForFunction(on => !!document.pointerLockElement === on, on, {timeout: 10000});
  // It goes round and far to one side, much further than the screen is wide.
  const turn = async () => {
    let [x, y] = [640, 400], gone = [0, 0];
    for (let i = 0; i < 150; ++i) {
      const to = [640 + Math.round(200 * Math.sin(i / 5)), 400 + Math.round(150 * Math.sin(i / 7))];
      await page.mouse.move(...to);
      gone = [gone[0] + to[0] - x, gone[1] + to[1] - y];
      [x, y] = to;
      await page.waitForTimeout(16);
    }
    return gone;
  };
  for (const [what, ...program] of [['a program that puts the pointer back', 'C:\\t\\turns.exe'],
                                    ['a page in Chrome', 'C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe', '--no-first-run', '--no-default-browser-check',
                                     '--start-maximized', '--user-data-dir=C:\\Users\\Public\\chrome-turns', 'http://127.0.0.1:8097/']]) {
    try {
      run(...program);
      await until(`${what} is there`, t => t.includes('free'), 60);
      await page.waitForTimeout(3000);
      await page.mouse.move(600, 380);
      await page.mouse.move(640, 400);
      await page.mouse.down();
      await page.mouse.up();
      await until(`${what} takes the mouse`, t => t.includes('holds'));
      await locked(true);
      await page.waitForTimeout(500);
      const from = (await title()).match(/-?\d+/g).map(Number);
      const gone = await turn();
      const near = t => { const n = t.match(/-?\d+/g).map(Number); return Math.abs(n[0] - from[0] - gone[0]) <= 8 && Math.abs(n[1] - from[1] - gone[1]) <= 8 && n[2] === from[2]; };
      await until(`${what} hears how far it went (${gone})`, near);
      await page.evaluate(() => document.exitPointerLock());  // as the browser does on Escape
      await until(`${what} lets it go on Escape`, t => t.includes('free'));
      await page.waitForFunction(() => document.documentElement.dataset.holds === 'false', null, {timeout: 10000});
      console.log(`PASS  ${what}: the mouse is free again`);
    } catch (e) {
      failed = 1;
      console.log(`FAIL  ${e.message}`);
    }
    run('taskkill.exe', '/f', '/im', program[0].split('\\').pop());
    await page.waitForTimeout(3000);
  }
} finally {
  await browser.close();
  server.close();
}
process.exit(failed);
