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
  const context = await browser.newContext({viewport: {width: 1280, height: 800}, ignoreHTTPSErrors: true});
  await ears(context);
  const page = await context.newPage();
  page.on('console', m => console.log(`[page] ${m.text()}`));
  let bytes = 0;  // of the desktop's pictures
  page.on('websocket', s => s.url().endsWith('/session') && s.on('framereceived', ({payload}) => { bytes += payload.length; }));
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
  // Until it stays: on a slow processor the desktop's window is white for a while before the wallpaper is in it.
  for (const began = Date.now(); Date.now() - began < 90000;) {
    if ((n = await colours()) < 20) await page.waitForTimeout(1000);
    else {
      await page.waitForTimeout(8000);  // the rest of the desktop
      if ((n = await colours()) >= 20) break;
      console.log(`the desktop had a picture and lost it, ${Math.round((Date.now() - began) / 1000)} s after the first look`);
    }
  }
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
  await page.click('#ball');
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
  // The page's own Start, with what Windows has. The first time the icons take a while.
  const began = Date.now();
  await page.waitForFunction(() => document.querySelectorAll('#pinned img').length > 4 && document.querySelectorAll('#everything button').length > 10, null, {timeout: 60000});
  await picture(page, 'start');
  console.log(`ok      programs in the Start menu, after ${Math.round((Date.now() - began) / 1000)} s: ${await page.locator('#everything button').allTextContents()}`);

  // A window that is dragged stays in one piece: Notepad's white is as far left in every row, whenever one looks.
  // As large as the pictures that tests/win11/measure.ps1 takes of the real one, to be put beside them.
  await page.keyboard.press('Escape');
  await page.setViewportSize({width: 1024, height: 768});
  await page.waitForTimeout(4000);
  await picture(page, 'taskbar_1024x768');
  await page.click('#start');
  await page.waitForTimeout(1500);
  await picture(page, 'start_1024x768');
  await page.keyboard.press('Escape');
  await page.setViewportSize({width: 1920, height: 1080});
  await page.waitForTimeout(4000);
  await page.click('#show-desktop');
  await page.waitForTimeout(2000);
  await page.keyboard.press('Meta');
  await page.waitForTimeout(1500);
  await page.keyboard.type('notepad', {delay: 100});
  await page.waitForTimeout(1500);
  await page.keyboard.press('Enter');
  // As it is seen: while it is dragged the window has a canvas of its own, over the desktop's.
  const edges = () => page.evaluate(() => {
    const screen = document.getElementById('screen'), scale = screen.width / screen.getBoundingClientRect().width;
    const c = new OffscreenCanvas(screen.width, screen.height), paint = c.getContext('2d');
    paint.drawImage(screen, 0, 0);
    for (const own of document.querySelectorAll('#lift > div > canvas')) {
      const at = own.getBoundingClientRect();
      paint.drawImage(own, Math.round(at.left * scale), Math.round(at.top * scale));
    }
    const d = new Uint32Array(paint.getImageData(0, 0, c.width, c.height).data.buffer), found = [];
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
  // Its button, and what is over it: a picture of each of its windows, all of which is there though one has been behind another.
  const button = page.locator('#taskbar .program.front');
  if (!await button.locator('img').count()) throw new Error('Notepad has no button with an icon on the taskbar');
  await button.hover();
  const white = () => page.evaluate(() => [...document.querySelectorAll('.preview canvas')].map(c => {
    if (c.width < 50) return 0;
    const d = new Uint32Array(c.getContext('2d').getImageData(0, 0, c.width, c.height).data.buffer);
    return Math.round(d.filter(p => p === 0xffffffff).length / d.length * 100);
  }));
  const whole = shares => shares.length && shares.every(share => share > 40);
  for (let i = 0; i < 30 && !whole(await white()); ++i) await page.waitForTimeout(200);
  await page.waitForTimeout(500);
  await picture(page, 'preview');
  console.log(`${await white()} % of the pictures are white`);
  if (!whole(await white())) throw new Error('the taskbar does not show what Notepad looks like');
  console.log('ok      a button for Notepad, with its icon and its pictures');
  await page.mouse.move(900, 20);
  await page.waitForTimeout(500);
  // The menu of the taskbar's empty part starts Task Manager, or brings it when it runs. It has one window: its button puts that
  // away and brings it.
  await page.mouse.click(60, 1056, {button: 'right'});
  await page.getByRole('menuitem', {name: /^(Task Manager|任务管理器)$/}).click();
  const manager = page.locator('#taskbar .program', {has: page.locator('button[aria-label*="Task Manager"], button[aria-label*="任务管理器"]')}).first();
  const state = () => page.evaluate(() => webntShell.windows.filter(w => /taskmgr/i.test(w[2])).map(w => [w[3], w[0] === webntShell.front]).join());
  await page.waitForFunction(() => webntShell.windows.some(w => /taskmgr/i.test(w[2]) && w[0] === webntShell.front && !w[3]), null, {timeout: 60000});
  await page.waitForTimeout(1000);
  console.log('ok      Task Manager, from the menu of the taskbar');
  // Where there is little of a processor this takes a while. What happens meanwhile is said, to tell slow from wrong.
  for (const wanted of ['1,false', '0,true', '1,false']) {
    await manager.locator('button').click();
    const clicked = Date.now(), seen = [];
    let now = '';
    while (now !== wanted && Date.now() - clicked < 30000) {
      now = await state();
      const front = await page.evaluate(() => webntShell.windows.find(w => w[0] === webntShell.front)?.[1] ?? `${webntShell.front}`);
      const line = `${now}, in front: ${front}`;
      if (!seen.at(-1)?.endsWith(line)) seen.push(`${Date.now() - clicked} ms: ${line}`);
      if (now !== wanted) await page.waitForTimeout(200);
    }
    console.log(`the button of Task Manager, to ${wanted}: ${seen.join('; ')}`);
    if (now !== wanted) {
      await picture(page, 'button');
      throw new Error(`the button of Task Manager: ${now}, not ${wanted}`);
    }
  }
  await page.mouse.move(900, 20);
  await page.waitForTimeout(1500);
  console.log('ok      a button puts its window away and brings it');
  let x = window[Math.floor(window.length / 2)][0] + 250;
  let y = window[0][1] - 15;  // its caption, a grey strip above the white of the menu
  await page.mouse.move(x, y);
  await page.mouse.down();
  let worst = 0, places = new Set(), looks = 0, begun = bytes, apart = 0, late = 0;
  const grabbed = window[Math.floor(window.length / 2)][0] - x;
  for (let i = 0; i < 150; ++i) {
    x += i % 60 < 30 ? 12 : -12;
    y += i % 40 < 20 ? 6 : -6;
    await page.mouse.move(x, y);
    if (i % 3) continue;
    const now = await edges();
    ++looks;
    if (await page.evaluate(() => document.querySelectorAll('#lift canvas').length)) {
      if (!apart++) {
        await page.waitForTimeout(1000);
        console.log(`the window is apart after ${bytes - begun} bytes`);
        begun = bytes;
      } else if (Math.abs(now[Math.floor(now.length / 2)]?.[0] - x - grabbed) > 1) {
        ++late;
      }
    }
    places.add(now[Math.floor(now.length / 2)]?.[0]);
    if (astray(now) > worst) {
      worst = astray(now);
      if (worst > usual + 2) await picture(page, 'torn');
    }
  }
  await picture(page, 'dragged');
  const moving = bytes - begun;
  await page.mouse.up();
  console.log(`apart in ${apart} of ${looks} looks, not at the pointer in ${late}; ${moving} bytes for all the way`);
  if (apart < looks / 2) throw new Error('the browser did not get the window by itself');
  if (late) throw new Error('the window was not where the pointer took it');
  if (moving > 200000) throw new Error('a window that is dragged is sent again and again');
  await page.waitForFunction(() => !document.querySelector('#lift canvas'), null, {timeout: 5000});
  const dropped = await edges();
  if (Math.abs(dropped[Math.floor(dropped.length / 2)][0] - x - grabbed) > 1) throw new Error('the window is not where it was let go');
  console.log(`dragged: ${places.size} places in ${looks} looks, at most ${worst} rows astray, ${usual} at rest`);
  if (places.size < 5) throw new Error('the window has not moved');
  if (worst > usual + 2) throw new Error('a window that was dragged was shown in pieces');
  // The same desktop on a phone and then here again: Windows draws all the pixels of each, and its taskbar begins anew for that.
  const pocket = await browser.newContext({viewport: {width: 412, height: 750}, deviceScaleFactor: 2.75, hasTouch: true, isMobile: true,
                                           ignoreHTTPSErrors: true, storageState: await context.storageState()});
  const phone = await pocket.newPage();
  const now_there = where => where.evaluate(() => {
    const c = document.getElementById('screen');
    return [c?.width / innerWidth, document.querySelectorAll('#taskbar .program img').length, document.getElementById('taskbar')?.offsetHeight];
  });
  await phone.goto(url);
  const looks_right = async (where, name, scale) => {
    let now;
    const began = Date.now(), right = () => Math.abs(now[0] - scale) < 0.01 && now[1] > 0 && now[2] === 48;
    do {
      await where.waitForTimeout(1000);
      now = await now_there(where);
    } while (!right() && Date.now() - began < 40000);
    console.log(`${name}: ${now[0]} pixels of Windows in one of the page's, ${now[1]} programs on the taskbar, after ${Date.now() - began} ms`);
    await where.waitForTimeout(4000);
    await picture(where, name);
    if (!right()) throw new Error(`Windows has not taken the scale of ${name}`);
  };
  await looks_right(phone, 'phone', 2.75);
  await pocket.close();
  await page.reload();
  await looks_right(page, 'computer', 1);
  // And a taller, sharper one with no computer looking: the screen is all the phone's, and fills it.
  await page.goto('about:blank');
  const taller = await browser.newContext({viewport: {width: 412, height: 762}, deviceScaleFactor: 3.5, hasTouch: true, isMobile: true,
                                           ignoreHTTPSErrors: true, storageState: await context.storageState()});
  const tall = await taller.newPage();
  await tall.goto(url);
  await looks_right(tall, 'tall phone', 3.5);
  const size = await tall.evaluate(() => [document.getElementById('screen').width, document.getElementById('screen').height]);
  console.log(`tall phone: a screen of ${size[0]} x ${size[1]}`);
  if (Math.abs(size[0] - 1442) > 2 || Math.abs(size[1] - 2667) > 2) throw new Error('the screen is not that of the tall phone');
  await taller.close();
  await page.goto(url);
  await looks_right(page, 'computer again', 1);
  await page.mouse.click(1, 1);  // the page was loaded anew: a browser plays only after a click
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
