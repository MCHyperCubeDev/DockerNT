// Runs a command while a browser with WebGPU looks at the gateway, whose address it is given. The GPU is SwiftShader: there is
// no real one where this is tested.
//   node browser.mjs ADDRESS COOKIE [--page FILE.png] -- COMMAND...      needs playwright in the folder it is started in, or globally
import {spawn} from 'node:child_process';
import {createRequire} from 'node:module';
import path from 'node:path';

const cut = process.argv.indexOf('--'), [address, cookie] = process.argv.slice(2), command = process.argv.slice(cut + 1);
const picture = process.argv.slice(2, cut).includes('--page') ? process.argv[process.argv.indexOf('--page') + 1] : null;
let playwright;
for (const at of [process.cwd(), '/tmp']) try { playwright ??= createRequire(path.join(at, 'x.js'))('playwright'); } catch {}
const browser = await playwright.chromium.launch({channel: process.env.CHROME_CHANNEL ?? 'chromium', args: [
  '--use-gl=angle', '--use-angle=swiftshader', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-features=Vulkan',
  '--disable-vulkan-surface', '--enable-unsafe-webgpu', '--enable-unsafe-swiftshader', '--disable-dev-shm-usage']});
let code = 1;
try {
  const context = await browser.newContext({viewport: {width: 1280, height: 720}});
  await context.addCookies([{name: 'webnt', value: cookie, url: address}]);
  const page = await context.newPage();
  page.on('console', m => console.log(`[page] ${m.text()}`));
  page.on('pageerror', e => console.log(`[page] ${e}`));
  page.on('worker', w => w.on('console', m => console.log(`[worker] ${m.text()}`)));
  await page.goto(`${address}?gpu=any`);
  const child = spawn(command[0], command.slice(1), {stdio: 'inherit'});
  code = await new Promise(done => child.on('close', done));
  if (picture) await page.screenshot({path: picture});
} finally {
  await browser.close();
}
process.exit(code ?? 1);
