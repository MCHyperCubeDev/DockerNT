// Opens the desktop of a real Windows in a browser, takes pictures of it and hears what programs on it play
// (C:\t\tone.exe: scripts/test_x64_sound.sh), if it is told the name of the session.
//   WEBNT_PASSWORD=... node tests/x64/desktop/windows.mjs URL FOLDER [folder that has node_modules/playwright [SESSION]]
import {execFileSync} from 'node:child_process';
import {createRequire} from 'node:module';
import path from 'node:path';
import {ears, hear} from './listen.mjs';

const [url, out, tools = '.', session] = process.argv.slice(2);
const {chromium} = createRequire(path.resolve(tools, 'x.js'))('playwright');
// The pictures go into the log as well, so that it alone shows what the browser did.
const picture = async (page, name) => {
  await page.screenshot({path: path.join(out, `${name}.png`)});
  const small = await page.screenshot({type: 'jpeg', quality: 60});
  console.log(`[picture ${name}]\n${small.toString('base64').replace(/.{1,4000}/g, '$&\n')}[end of ${name}]`);
};
// Programs are started past the gateway, which does not let a browser do it.
const run = (...program) => execFileSync('python3', ['-c', `import socket, sys
s = socket.socket(socket.AF_UNIX)
s.connect('\\0' + sys.argv[1])
s.sendall('\\t'.join(['r', *sys.argv[2:]]).encode() + b'\\n')`, session, ...program]);
const browser = await chromium.launch();
try {
<<<<<<< HEAD
  const context = await browser.newContext({viewport: {width: 1280, height: 800}});
  await ears(context);
  const page = await context.newPage();
=======
  const page = await browser.newPage({viewport: {width: 1280, height: 800}, ignoreHTTPSErrors: true});
>>>>>>> origin/claude/project-thread-7p2jv0
  page.on('console', m => console.log(`[page] ${m.text()}`));
  await page.goto(url);
  await page.fill('input[type=password]', process.env.WEBNT_PASSWORD);
  await page.keyboard.press('Enter');
  await page.waitForSelector('#screen', {state: 'attached'});  // the other page
  // How many colours the busiest line has: the kernel's own background has one or two in a line.
  const colours = () => page.evaluate(() => {
    const c = document.getElementById('screen');
    if (!c?.width) return 0;
    const d = new Uint32Array(c.getContext('2d').getImageData(0, 0, c.width, c.height).data.buffer);
    let most = 0;
    for (let y = 0; y < c.height; y += 7) most = Math.max(most, new Set(d.subarray(y * c.width, (y + 1) * c.width)).size);
    return most;
  });
  let n = 0;
  for (let i = 0; i < 60 && (n = await colours()) < 20; ++i) await page.waitForTimeout(1000);
  await page.waitForTimeout(8000);  // the rest of the desktop
  await picture(page, 'desktop');
  n = await colours();
  console.log(`${n} colours in one line, ${await page.evaluate(() => document.documentElement.dataset.pictures)} pictures, "${await page.textContent('#say')}"`);
  if (n < 20) throw new Error('nothing has drawn a desktop');
  // The desktop is as large as the window, whatever becomes of it.
  for (const [width, height] of [[1600, 900], [820, 1100], [1920, 1080]]) {
    await page.setViewportSize({width, height});
    await page.waitForFunction(([w, h]) => {
      const c = document.getElementById('screen').getBoundingClientRect();
      return Math.abs(c.width - w) < 1 && Math.abs(c.height - h) < 1;
    }, [width, height], {timeout: 15000});
    await page.waitForTimeout(4000);
    await picture(page, `desktop_${width}x${height}`);
  }
  await page.mouse.move(960, 2);
  await page.click('#full');
  await page.waitForFunction(() => document.fullscreenElement);
  await page.waitForFunction(() => {
    const c = document.getElementById('screen').getBoundingClientRect();
    return Math.abs(c.width - innerWidth) < 1 && Math.abs(c.height - innerHeight) < 1;
  });
  console.log(`ok      full screen: ${await page.evaluate(() => `${innerWidth}x${innerHeight}`)}`);
  await page.evaluate(() => document.exitFullscreen());
  await page.keyboard.press('Meta');
  await page.waitForTimeout(4000);
  // Icons of what is pinned: without them the row is of one colour. The first time they take a while.
  const pinned = () => page.evaluate(() => {
    const c = document.getElementById('screen'), scale = c.width / c.getBoundingClientRect().width;
    const [x, y, w, h] = [30, innerHeight - 570, 560, 40].map(n => Math.round(n * scale));
    return new Set(new Uint32Array(c.getContext('2d').getImageData(x, y, w, h).data.buffer)).size;
  });
  const began = Date.now();
  while (await pinned() < 100 && Date.now() - began < 60000) await page.waitForTimeout(1000);
  await picture(page, 'start');
  if (await pinned() < 100) throw new Error('the Start menu has no programs');
  console.log(`ok      programs in the Start menu, after ${Math.round((Date.now() - began) / 1000)} s`);

  // A window that is dragged stays in one piece: Notepad's white is as far left in every row, whenever one looks.
  await page.keyboard.press('Escape');
  await page.mouse.click(1919, 1070);  // shows the desktop
  await page.waitForTimeout(2000);
  await page.keyboard.press('Meta');
  await page.waitForTimeout(1500);
  await page.keyboard.type('notepad', {delay: 100});
  await page.waitForTimeout(1500);
  await page.keyboard.press('Enter');
  const edges = () => page.evaluate(() => {
    const c = document.getElementById('screen'), scale = c.width / c.getBoundingClientRect().width;
    const d = new Uint32Array(c.getContext('2d').getImageData(0, 0, c.width, c.height).data.buffer), found = [];
    for (let y = 0; y < c.height; y += 8) {
      for (let x = 0, white = 0; x < c.width; ++x) {
        white = d[y * c.width + x] === 0xffffffff ? white + 1 : 0;
        if (white === 300) { found.push([Math.round((x - 299) / scale), Math.round(y / scale)]); break; }
      }
    }
    return found;
  });
  // The rows of text have less white: what counts is where most rows begin, and how many begin elsewhere.
  const astray = found => {
    const many = new Map();
    for (const [x] of found) many.set(x, (many.get(x) ?? 0) + 1);
    return found.length - Math.max(0, ...many.values());
  };
  let window = [];
  for (let i = 0; i < 40 && (window = await edges()).length < 20; ++i) await page.waitForTimeout(500);
  await page.waitForTimeout(2000);
  window = await edges();
  await picture(page, 'notepad');
  if (window.length < 20) throw new Error('Notepad has not come');
  const usual = astray(window);
  let x = window[Math.floor(window.length / 2)][0] + 250;
  let y = window[0][1] + 10;  // its caption, which is white too
  await page.mouse.move(x, y);
  await page.mouse.down();
  let worst = 0, places = new Set(), looks = 0;
  for (let i = 0; i < 150; ++i) {
    x += i % 60 < 30 ? 12 : -12;
    y += i % 40 < 20 ? 6 : -6;
    await page.mouse.move(x, y);
    if (i % 3) continue;
    const now = await edges();
    ++looks;
    places.add(now[Math.floor(now.length / 2)]?.[0]);
    if (astray(now) > worst) {
      worst = astray(now);
      if (worst > usual + 2) await picture(page, 'torn');
    }
  }
  await picture(page, 'dragged');
  await page.mouse.up();
  console.log(`dragged: ${places.size} places in ${looks} looks, at most ${worst} rows astray, ${usual} at rest`);
  if (places.size < 5) throw new Error('the window has not moved');
  if (worst > usual + 2) throw new Error('a window that was dragged was shown in pieces');
  if (session) {
    const until = async (what, test) => {
      let heard;
      for (let i = 0; i < 150; ++i) {
        heard = await hear(page);
        if (heard.length && test(...heard)) return console.log(`PASS: ${what}: ${JSON.stringify(heard)}`);
        await page.waitForTimeout(200);
      }
      throw new Error(`not heard: ${what}: ${JSON.stringify(heard)}`);
    };
    const near = (a, b) => Math.abs(a - b) < 10;
    run('C:\\t\\tone.exe', 'C:\\Windows\\Media\\Alarm01.wav');
    await until('a sound of Windows', left => left.loud > 0.01);
    run('C:\\t\\tone.exe');
    await until('a program, left and right', (left, right) => near(left.pitch, 1000) && near(right.pitch, 3000));
    const gaps = [];
    for (let i = 0; i < 20; ++i) {
      gaps.push(Math.max(...(await hear(page)).map(ear => ear.silence)));
      await page.waitForTimeout(170);  // as long as what is looked at
    }
    console.log(`the longest silence in it, 20 times, in samples: ${gaps.join(' ')}`);
  }
  console.log('PASS: something drew a desktop, and the browser shows it. Look at the pictures.');
} finally {
  await browser.close();
}
