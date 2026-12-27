// Opens the desktop of a real Windows in a browser, takes pictures of it and hears what programs on it play
// (C:\t\tone.exe: scripts/test_x64_sound.sh).
//   WEBNT_PASSWORD=... node tests/x64/desktop/windows.mjs URL SESSION FOLDER [folder that has node_modules/playwright]
import {execFileSync} from 'node:child_process';
import {createRequire} from 'node:module';
import path from 'node:path';
import {ears, hear} from './listen.mjs';

const [url, session, out, tools = '.'] = process.argv.slice(2);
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
  const context = await browser.newContext({viewport: {width: 1280, height: 800}});
  await ears(context);
  const page = await context.newPage();
  page.on('console', m => console.log(`[page] ${m.text()}`));
  await page.goto(url);
  await page.fill('#password', process.env.WEBNT_PASSWORD);
  await page.click('button');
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
  await page.keyboard.press('Meta');
  await page.waitForTimeout(4000);
  await picture(page, 'start');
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
  console.log('PASS: something drew a desktop, and the browser shows it. Look at the pictures.');
} finally {
  await browser.close();
}
