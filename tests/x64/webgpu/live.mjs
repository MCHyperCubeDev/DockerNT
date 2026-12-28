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
  result(['VP9', 'H.264'].every(c => video.includes(`${c} by the browser: right`)), 'the browser decodes VP9 and H.264 for a program of Windows, and every picture is right');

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
} finally {
  await browser.close();
}
process.exit(failed);
