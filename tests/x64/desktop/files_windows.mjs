// The shared folder (web/desktop/files.py) with a real Windows: a file that the page sends is there for its programs, what they save there comes
// to the browser, and so does what is dragged to Downloads in Explorer.
//   WEBNT_PASSWORD=... node tests/x64/desktop/files_windows.mjs URL DIR SESSION [folder that has node_modules/playwright]
import {strict as assert} from 'node:assert';
import {execFileSync} from 'node:child_process';
import {createRequire} from 'node:module';
import {existsSync, readFileSync, writeFileSync} from 'node:fs';
import path from 'node:path';

const [url, dir, session, tools = '.'] = process.argv.slice(2);
const {chromium} = createRequire(path.resolve(tools, 'x.js'))('playwright');
const run = (...program) => execFileSync('python3', ['-c', `import socket, sys
s = socket.socket(socket.AF_UNIX)
s.connect('\\0' + sys.argv[1])
s.sendall('\\t'.join(['r', *sys.argv[2:]]).encode() + b'\\n')`, session, ...program]);
const browser = await chromium.launch({env: {...process.env, LC_ALL: 'C.UTF-8'}});
try {
  const page = await browser.newPage({viewport: {width: 1280, height: 800}, acceptDownloads: true});
  page.on('console', m => console.log(`[page] ${m.text()}`));
  await page.goto(url);
  await page.fill('input[type=password]', process.env.WEBNT_PASSWORD);
  await page.keyboard.press('Enter');
  await page.waitForSelector('#screen', {state: 'attached'});
  const wait = ms => page.waitForTimeout(ms);
  const picture = async name => {
    await page.screenshot({path: path.join(dir, 'out', `${name}.png`)});
    const small = await page.screenshot({type: 'jpeg', quality: 60});
    console.log(`[picture ${name}]\n${small.toString('base64').replace(/.{1,4000}/g, '$&\n')}[end of ${name}]`);
  };
  const home = path.join(dir, 'rootfs/Users/user'), item = name => page.locator('#files-list button', {hasText: name});
  const show = async () => { await page.click('#ball'); if (await page.locator('#share').isVisible()) await page.click('#share'); await page.waitForSelector('#files'); };
  const hide = async () => { await page.keyboard.press('Escape'); await page.waitForSelector('#files', {state: 'hidden'}); };
  const taken = async name => {
    const [file] = await Promise.all([page.waitForEvent('download'), item(name).click({timeout: 30000})]);
    return readFileSync(await file.path());
  };
  await wait(8000);

  const body = Buffer.from('from the browser 你好\r\n');
  await show();
  await page.setInputFiles('#files input[type=file]', [{name: '说明 1.txt', mimeType: '', buffer: body}]);
  await item('说明 1.txt').waitFor({timeout: 30000});
  const said = path.join(dir, 'rootfs/Users/Public/copied.log');
  // The Chinese name as cmd finds it: a script has another code page. How its copy does with such names, wherever they are, is only written down.
  writeFileSync(path.join(dir, 'rootfs/Users/Public/copy.cmd'), ['@echo off', 'cd /d C:\\Users\\user\\Downloads', 'set said=C:\\Users\\Public\\copied.log', 'dir > %said% 2>&1',
    'for %%f in (*1.txt) do type "%%f" > ..\\read.tmp 2>> %said%', 'copy /y /b ..\\read.tmp copied.dat >> %said% 2>&1',
    'echo by wildcard >> %said%', 'copy /y /b *1.txt ..\\a.tmp >> %said% 2>&1', 'echo by name >> %said%', 'for %%f in (*1.txt) do copy /y /b "%%f" ..\\b.tmp >> %said% 2>&1',
    'mkdir C:\\Users\\Public\\names', 'for %%f in (*1.txt) do type "%%f" > "C:\\Users\\Public\\names\\%%f"', 'cd C:\\Users\\Public\\names', 'echo its own, elsewhere >> %said%', 'copy /y /b *1.txt c.dat >> %said% 2>&1',
    'del /q *1.txt', 'echo x> "a 1.txt"', 'echo in English >> %said%', 'copy /y /b *1.txt d.dat >> %said% 2>&1', ''].join('\r\n'));
  run('cmd.exe', '/c', 'C:\\Users\\Public\\copy.cmd');
  const copied = await taken('copied.dat').catch(error => error);
  await picture('shared_folder');
  await wait(3000);
  console.log(String(existsSync(said) && readFileSync(said)));
  if (Buffer.isBuffer(copied) && copied.equals(body)) console.log('ok      a program reads what the page has sent, and the page gets what it saves');
  else console.log(`FAIL    what a program has copied: ${copied}`), process.exitCode = 1;  // Explorer is looked at all the same
  await hide();

  // Where the row is that has just been chosen by typing its name: what has the colour of that now.
  writeFileSync(path.join(home, 'zz dragged.txt'), 'dragged');
  run('explorer.exe', 'C:\\Users\\user');
  await wait(12000);
  await page.keyboard.down('Alt'), await page.keyboard.press('Space'), await page.keyboard.up('Alt');
  await wait(700);
  await page.keyboard.press('x');
  await wait(3000);
  const pixels = () => page.evaluate(() => {
    const c = document.getElementById('screen');
    return [...new Uint32Array(c.getContext('2d').getImageData(0, 0, 1280, 740).data.buffer)];
  });
  const row = async name => {
    await page.mouse.click(900, 640);  // nothing is there: nothing is chosen
    await wait(1500);
    const before = await pixels();
    await page.keyboard.type(name, {delay: 60});
    await wait(1500);
    const now = await pixels(), count = new Map();
    now.forEach((p, i) => { if (p !== before[i] && i % 1280 > 250 && i / 1280 > 150) count.set(p, (count.get(p) ?? 0) + 1); });
    const [colour] = [...count].sort((a, b) => b[1] - a[1])[0] ?? [], at = [];
    now.forEach((p, i) => { if (p === colour && p !== before[i] && i % 1280 > 250) at.push(i); });
    const xs = at.map(i => i % 1280).sort((a, b) => a - b), ys = at.map(i => Math.floor(i / 1280)).sort((a, b) => a - b), middle = a => a[a.length >> 1];
    console.log(`${name}: ${at.length} dots around ${middle(xs)}, ${middle(ys)}`);
    return {x: xs[0] + 40, y: middle(ys)};
  };
  const to = await row('down');
  await picture('shared_folder_explorer');
  const from = await row('zz');
  await page.mouse.move(from.x, from.y);
  await page.mouse.down();
  for (let i = 1; i <= 20; ++i) await page.mouse.move(from.x + (to.x - from.x) * i / 20, from.y + (to.y - from.y) * i / 20), await wait(40);
  await wait(800);
  await picture('shared_folder_dragging');
  await page.mouse.up();
  await wait(3000);
  await picture('shared_folder_dragged');
  assert.ok(existsSync(path.join(home, 'Downloads/zz dragged.txt')), 'Explorer has moved it to Downloads');
  await show();
  assert.equal(String(await taken('zz dragged.txt')), 'dragged');
  console.log('ok      what is dragged to Downloads in Explorer comes to the browser');
  await hide();
  run('taskkill.exe', '/f', '/im', 'explorer.exe');
} finally {
  await browser.close();
}
