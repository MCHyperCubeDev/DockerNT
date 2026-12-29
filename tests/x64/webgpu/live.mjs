// Windows' programs draw with the GPU of a browser that looks at the desktop. The GPU is SwiftShader here: software.
//   DIR=(the installed Windows) node live.mjs ADDRESS COOKIE       started in the folder that has node_modules/playwright
import {execFile, spawn} from 'node:child_process';
import {createRequire} from 'node:module';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..'), dir = process.env.DIR;
const [address, cookie] = process.argv.slice(2);
const {chromium} = createRequire(path.join(process.cwd(), 'x.js'))('playwright');
const browser = await chromium.launch({channel: 'chromium', args: [
  '--use-gl=angle', '--use-angle=swiftshader', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-features=Vulkan',
 '--enable-unsafe-webgpu', '--enable-unsafe-swiftshader', '--disable-dev-shm-usage']});
let failed = 0;
const result = (good, what) => { console.log(`${good ? 'PASS' : 'FAIL'}  ${what}`); if (!good) failed = 1; };
// Scenes with what the browser's WebGPU has nothing for (driver/webgpu/draw.cpp).
const kMissing = ['geometry', 'tessellation', 'stream output'];
const kPixels = 40;  // at the edges of shapes two GPUs may differ

try {
  const context = await browser.newContext({viewport: {width: 1280, height: 800}});
  await context.addCookies([{name: 'webnt', value: cookie, url: address}]);
  const page = await context.newPage();
  page.on('console', m => console.log(`[page] ${m.text()}`));
  page.on('pageerror', e => console.log(`[page] ${e}`));
  await page.goto(`${address}?gpu=any`);
  await page.waitForFunction(() => Number(document.documentElement.dataset.pictures) > 0, null, {timeout: 60000});
  const picture = async name => {
    const jpeg = await page.screenshot({type: 'jpeg', quality: 70});
    console.log(`[picture ${name}]\n${jpeg.toString('base64').replace(/.{4000}/g, '$&\n')}\n[end of ${name}]`);
  };

  // The scenes, by a program outside of the session.
  const out = await new Promise(done => execFile('./pocketnt', ['--root', 'rootfs', '--log', 'out/gpu.log', '-v', '--no-console', 'C:\\t\\gpu.exe', '-v'],
    {cwd: dir, env: {...process.env, WEBNT_GPU: 'test.gpu'}, timeout: 120000, maxBuffer: 1 << 26}, (e, stdout, stderr) => done(stdout + stderr)));
  console.log(out);
  const scenes = [...out.matchAll(/^([\w ]+): (same|DIFFERENT)[^\n]*((?:\n    [^\n]*)*)/gm)];
  let same = 0;
  for (const [, name, how, why] of scenes) {
    const off = Number(why.match(/(\d+) pixels off/)?.[1] ?? 0), good = how === 'same' || (off <= kPixels && !/number/.test(why));
    if (good) ++same;
    else if (!kMissing.includes(name)) result(false, `the scene "${name}"`);
  }
  result(scenes.length >= 40 && same >= scenes.length - kMissing.length, `${same} of ${scenes.length} scenes are as WARP draws them (not there yet: ${kMissing.join(', ')})`);

  // Videos that the browser decodes.
  const video = await new Promise(done => execFile('./pocketnt', ['--root', 'rootfs', '--log', 'out/decode.log', '-v', '--no-console', 'C:\\t\\decode.exe'],
    {cwd: dir, env: {...process.env, WEBNT_GPU: 'test.gpu'}, timeout: 60000}, (e, stdout, stderr) => done(stdout + stderr + (e ? `\nit ended with ${e.code ?? e.signal}` : ''))));
  console.log(video);
  result(['VP9', 'H.264', 'AV1'].every(c => video.includes(`${c} by the browser: right`)), 'the browser decodes VP9, H.264 and AV1 for a program of Windows, and every picture is right');

  // Windows on the desktop.
  const start = program => new Promise(done => {
    const p = spawn('python3', [path.join(root, 'scripts/desktop_picture.py'), 'test', path.join(dir, 'out/live.png'), '--settle', '3', ...program], {stdio: 'inherit'});
    p.on('close', done);
  });
  await start(['--run', 'C:\\t\\layers.exe', '--title', 'layers', '--wait', '40']);
  await page.waitForTimeout(3000);
  await picture('layers');
  const colors = async places => page.evaluate(async ([png, places]) => {
    const image = await createImageBitmap(new Blob([Uint8Array.from(atob(png), c => c.charCodeAt(0))]));
    const c = new OffscreenCanvas(image.width, image.height).getContext('2d');
    c.drawImage(image, 0, 0);
    return places.map(([x, y]) => [...c.getImageData(x, y, 1, 1).data].slice(0, 3));
  }, [(await page.screenshot({type: 'png'})).toString('base64'), places]);
  const near = (at, expected) => expected.every((e, i) => e.every((v, k) => Math.abs(v - at[i][k]) <= 2));
  const at = await colors([[120, 120], [300, 120], [120, 260], [300, 260], [600, 120], [700, 120], [600, 260], [700, 260], [370, 180], [450, 180], [530, 180]]);
  const expected = [[255, 0, 0], [0, 255, 0], [128, 0, 0], [0, 128, 0], [0, 0, 255], [255, 255, 255], [0, 0, 128], [128, 128, 128], [255, 200, 0], [255, 200, 0], [255, 200, 0]];
  console.log(JSON.stringify(at));
  result(near(at, expected), 'windows that the browser\'s GPU draws, and one over them');
  result(await page.evaluate(() => document.querySelectorAll('#behind canvas').length) === 2, 'their pictures stay in the browser');

  // Surfaces of which only parts are drawn anew.
  await start(['--run', 'C:\\t\\pieces.exe', '--title', 'pieces two', '--wait', '40', '--settle', '6']);
  await page.waitForTimeout(2000);
  await picture('pieces');
  const red = [255, 0, 0], green = [0, 255, 0], blue = [0, 0, 255], yellow = [255, 255, 0];
  const parts = await colors([[110, 410], [130, 430], [170, 430], [170, 450], [260, 480], [310, 510], [370, 570], [390, 590], [310, 410], [505, 405], [525, 425], [775, 575], [625, 475], [650, 450]]);
  console.log(JSON.stringify(parts));
  result(near(parts, [red, green, green, yellow, yellow, yellow, blue, red, red, red, green, green, green, red]), 'what is not drawn anew of a surface stays');

  // Chrome, which draws all of itself with Direct3D 11 (by ANGLE). The page is from this computer.
  const page1 = `data:text/html,<title>Drawn</title><body style="margin:0;background:%2300c040"><div style="width:200px;height:3000px;background:linear-gradient(red,blue)"></div>`;
  const chrome = 'C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe\t--no-first-run\t--no-default-browser-check\t--enable-logging\t--start-maximized\t';
  const opened = await start(['--run', chrome + page1, '--title', 'Drawn', '--wait', '90', '--settle', '6']);
  result(opened === 0, 'Chrome starts');
  await picture('chrome');
  const canvases = await page.evaluate(() => [...document.querySelectorAll('#behind canvas')].map(c => `${c.style.left} ${c.style.top} ${c.style.width} ${c.style.height}`));
  console.log('canvases', canvases);
  result(canvases.length > 0, 'Chrome is drawn by the browser\'s GPU');
  console.log(`[time] still from ${new Date().toISOString()}`);
  await page.waitForTimeout(5000);
  console.log(`[time] scrolling from ${new Date().toISOString()}`);
  await page.mouse.move(640, 500);
  for (let i = 0; i < 20; ++i) await page.mouse.wheel(0, i < 10 ? 120 : -120), await page.waitForTimeout(250);
  await picture('scrolled');

  // From far away, what the mouse does is shown before the server knows of it: here it hears of everything 700 ms late.
  const page3 = `data:text/html,<title>Lines</title><body style="font:16px/24px sans-serif;margin:20px"><script>for(let n=0;n<400;n++)document.write('<div>Line '+n+' of a page to scroll, '+(n*7919%25997)+'</div>')</script>`;
  result(await start(['--run', chrome + page3, '--title', 'Lines', '--wait', '60', '--settle', '6']) === 0, 'a page to scroll opens');
  await page.evaluate(() => { open_twin = () => {}, twin?.close(); const now = socket.send.bind(socket); socket.send = line => setTimeout(() => now(line), 700); });
  const look = async () => (await page.screenshot({type: 'png'})).toString('base64');
  const alike = (a, b, x, y, width, height) => page.evaluate(async ([a, b, ...part]) => {  // how much, in percent
    const [one, other] = await Promise.all([a, b].map(async data => {
      const c = new OffscreenCanvas(1280, 800).getContext('2d');
      c.drawImage(await createImageBitmap(new Blob([Uint8Array.from(atob(data), c => c.charCodeAt(0))])), 0, 0);
      return new Uint32Array(c.getImageData(...part).data.buffer);
    }));
    return one.reduce((n, p, i) => n + (p === other[i]), 0) / one.length * 100;
  }, [a, b, x, y, width, height]);
  await page.waitForFunction(() => webntLine.away >= 700, null, {timeout: 30000});  // the page has noticed
  await page.mouse.move(640, 450);
  await page.waitForTimeout(3000);
  await page.mouse.wheel(0, 100);
  await page.waitForTimeout(5000);
  const before = await look();
  await page.mouse.wheel(0, 100);
  await page.waitForTimeout(400);
  const early = await look();
  await page.waitForTimeout(5000);
  const late = await look();
  await picture('wheel');
  const [moved, right] = [await alike(before, late, 20, 200, 400, 300), await alike(early, late, 20, 200, 400, 300)];
  result(moved < 95 && right > 99.5, `the wheel moves Chrome's page before the server does it: ${right.toFixed(1)} % is right already, ${moved.toFixed(1)} % without`);
  if (right <= 99.5) for (const w of page.workers()) console.log('panes', JSON.stringify(await w.evaluate(() => [...self.gpu?.shown ?? []].map(([name, {surface, looking, pointer, panes}]) => ({name, surface, looking, pointer, panes: panes?.all})))));

  await page.mouse.dblclick(900, 14);  // no longer maximized
  await page.waitForTimeout(5000);
  await page.mouse.move(640, 300);
  await page.waitForTimeout(3000);
  const chromes = () => page.evaluate(() => ahead.windows.find(w => w.layers));
  const window = await chromes();
  console.log('window', JSON.stringify(window));
  const grab = window?.grabs.toSorted((a, b) => b[2] - b[0] - a[2] + a[0])[0];
  if (grab) {
    const x = Math.round((grab[0] + grab[2]) / 2), y = Math.round((grab[1] + grab[3]) / 2);
    await page.mouse.move(x, y);
    await page.mouse.down();
    await page.mouse.move(x + 20, y + 15);
    await page.mouse.move(x + 60, y + 40);
    const box = await page.evaluate(() => { const all = [...document.querySelectorAll('#ahead canvas')]; return [all.length, all.at(-1)?.getBoundingClientRect().toJSON()]; });
    await picture('ahead');
    result(box[0] > 1 && Math.abs(box[1].x - window.rect[0] - 60) < 2 && Math.abs(box[1].y - window.rect[1] - 40) < 2, `Chrome's window goes with the pointer before the server knows: ${JSON.stringify(box)}`);
    await page.mouse.up();
    await page.waitForTimeout(5000);
    const there = await chromes();
    result(there?.rect[0] === window.rect[0] + 60 && there.rect[1] === window.rect[1] + 40 && await page.evaluate(() => !document.querySelector('#ahead canvas')), `and is there for the server too: ${there?.rect}`);
    await picture('dragged');

    // Put away with its button on the taskbar, and back.
    const button = page.locator('#taskbar .program button[aria-label*="Chrome"]').first();
    if (await button.count()) {
      const press = async () => {
        await button.click();
        await page.mouse.move(5, 5);  // no pictures of its windows over what is compared
      };
      const open = await look(), [l, t] = there.rect;
      await press();
      await page.waitForTimeout(5000);
      const its = () => page.evaluate(id => ahead.windows.find(w => w.id === id), window.id);
      result(!await its(), 'Chrome is put away');
      await press();
      await page.waitForTimeout(300);
      const back = await alike(open, await look(), l + 20, t + 20, 400, 300);
      console.log('ahead', JSON.stringify(await page.evaluate(() => [...document.querySelectorAll('#ahead canvas')].map(c => [c.width, c.height, c.style.left, c.style.top]))));
      await picture('back');
      result(back > 95, `it is back before the server knows: ${back.toFixed(1)} % as it was`);
      await page.waitForTimeout(5000);
      result(await its() && await page.evaluate(() => !document.querySelector('#ahead canvas')), 'and for the server too');
    } else {
      result(false, 'Chrome has a button on the taskbar');
    }
  } else {
    result(false, 'where Chrome can be dragged is known');
  }
  await page.evaluate(() => { delete socket.send; });

  // A page of which a small part moves all the time, seen from far away: the page hears of every picture half a second late.
  const page2 = `data:text/html,<title>Moving</title><body style="margin:0;background:%2300c040"><canvas id=c width=200 height=200 style="position:absolute;left:300px;top:200px"></canvas><script>let n=0;const p=c.getContext('2d');(function f(){p.fillStyle=n++%252?'red':'blue';p.fillRect(0,0,200,200);requestAnimationFrame(f)})()</script>`;
  await page.evaluate(() => { const now = window.kept; window.kept = numbers => setTimeout(() => now(numbers), 500); });
  result(await start(['--run', chrome + page2, '--title', 'Moving', '--wait', '60', '--settle', '6']) === 0, 'a page that moves opens');
  for (let i = 0; i < 6; ++i) {  // each time all of the window is drawn again
    await page.keyboard.press(i % 2 ? 'Control+Shift+Tab' : 'Control+Tab');
    await page.waitForTimeout(1500);
  }
  await page.waitForTimeout(2000);
  await picture('late');
  const shot = (await page.screenshot({type: 'png'})).toString('base64');
  const empty = await page.evaluate(async png => {  // how much shows the page behind the desktop
    const image = await createImageBitmap(new Blob([Uint8Array.from(atob(png), c => c.charCodeAt(0))]));
    const c = new OffscreenCanvas(image.width, image.height).getContext('2d');
    c.drawImage(image, 0, 0);
    const d = c.getImageData(0, 0, image.width, image.height - 60).data;
    let n = 0;
    for (let i = 0; i < d.length; i += 4) n += d[i] === 0x20 && d[i + 1] === 0x20 && d[i + 2] === 0x20;
    return n / d.length * 400;
  }, shot);
  result(empty < 2, `nothing of the window is empty when the page hears of its pictures late: ${empty.toFixed(1)} %`);

  // As many pictures as a fast screen shows. This one shows 60, and is only said to show more. Without WebGPU: here that is drawn by
  // the processor too, and slower than programs draw.
  await page.goto(`${address}?gpu=0`);
  await page.waitForTimeout(8000);
  const quick = `data:text/html,<title>Rate 0</title><body><div id="a" style="position:absolute;width:80px;height:80px;background:red"></div><script>let n=0,t=performance.now();(function f(now){a.style.left=now/4%25600+'px';++n;if(now-t>2000){document.title='Rate '+Math.round(n*1000/(now-t));n=0;t=now}requestAnimationFrame(f)})(t)</script>`;
  const rate = async (hertz, ...program) => {  // the title says how many there were in a second
    await page.evaluate(line => { say_hertz = () => {}; send(line); }, `H ${hertz}`);
    const titles = await new Promise(done => execFile('python3', [path.join(root, 'scripts/desktop_picture.py'), 'test', path.join(dir, 'out/live.png'), '--settle', '7', ...program],
      (e, stdout, stderr) => done(stdout + stderr)));
    console.log(titles);
    return Number(titles.match(/Rate (\d+)/)?.[1] ?? -1);
  };
  const usual = await rate(60, '--run', chrome + quick, '--title', 'Rate [1-9]', '--wait', '60'), fast = await rate(120);
  await picture('fast');
  result(usual > 50 && usual < 66 && fast > 90, `Chrome draws ${usual} pictures a second for a screen that shows 60, and ${fast} for one that shows 120`);
} finally {
  await browser.close();
}
process.exit(failed);
