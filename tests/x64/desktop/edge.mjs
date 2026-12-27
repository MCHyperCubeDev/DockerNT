// Edge in the container "cloud", drawn by the GPU of the browser that looks at the desktop through the address, and by the
// processor when that browser is asked not to. The GPU is SwiftShader: software.
//   WEBNT_PASSWORD=... node tests/x64/desktop/edge.mjs ADDRESS OUT [folder that has node_modules/playwright]
import {execFileSync, spawnSync} from 'node:child_process';
import {createRequire} from 'node:module';
import fs from 'node:fs';
import path from 'node:path';

const [address, out, tools] = process.argv.slice(2);
const {chromium} = createRequire(path.resolve(tools ?? '.', 'x.js'))('playwright');
const browser = await chromium.launch({channel: 'chromium', args: [
  '--use-gl=angle', '--use-angle=swiftshader', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-features=Vulkan',
  '--enable-unsafe-webgpu', '--enable-unsafe-swiftshader', '--disable-dev-shm-usage']});
const docker = (...a) => spawnSync('docker', a, {stdio: 'inherit'}).status;
let failed = 0;
try {
  execFileSync('docker', ['exec', '-i', 'cloud', 'sh', '-c', 'cat > /data/desktop_picture.py'], {input: fs.readFileSync('scripts/desktop_picture.py')});
  for (const gpu of ['any', '0']) {
    const context = await browser.newContext({viewport: {width: 1280, height: 800}, ignoreHTTPSErrors: true});
    const page = await context.newPage();
    page.on('pageerror', e => console.log(`[page] ${e}`));
    await page.goto(address);
    await page.fill('input[type=password]', process.env.WEBNT_PASSWORD);
    await page.keyboard.press('Enter');
    await page.waitForSelector('#screen', {state: 'attached'});
    await page.goto(`${address}?gpu=${gpu}`);
    await page.waitForFunction(() => Number(document.documentElement.dataset.pictures) > 0, null, {timeout: 60000});
    // Programs decide when they start.
    docker('exec', '-e', 'PYTHONPATH=/opt/webnt/web/desktop', 'cloud', 'python3', '/data/desktop_picture.py', 'webnt', '/data/out/edge.png', '--wait', '120', '--settle', '10', '--title', 'Drawn', '--run',
      ['C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe', '--no-first-run', '--start-maximized', `--user-data-dir=C:\\Users\\Public\\edge${gpu}`,
        'data:text/html,<title>Drawn</title><body style="background:%2300c040">'].join('\t'));
    const jpeg = await page.screenshot({path: path.join(out, `edge_${gpu}.jpg`), type: 'jpeg', quality: 60});
    const canvases = await page.evaluate(() => document.querySelectorAll('#behind canvas').length);
    const colour = await page.evaluate(async data => {
      const image = await createImageBitmap(new Blob([Uint8Array.from(atob(data), c => c.charCodeAt(0))]));
      const c = new OffscreenCanvas(image.width, image.height).getContext('2d');
      c.drawImage(image, 0, 0);
      return [...c.getImageData(640, 500, 1, 1).data].slice(0, 3);
    }, jpeg.toString('base64'));
    const good = canvases > 0 === (gpu !== '0') && [0, 192, 64].every((v, i) => Math.abs(v - colour[i]) < 12);
    console.log(`${good ? 'PASS' : 'FAIL'}  Edge, gpu=${gpu}: ${canvases} pictures in the browser, the page is ${colour}`);
    if (!good) {
      failed = 1;
      console.log(`[picture edge_${gpu}]\n${jpeg.toString('base64').replace(/.{4000}/g, '$&\n')}\n[end of edge_${gpu}]`);
    }
    docker('exec', '-e', 'PYTHONPATH=/opt/webnt/web/desktop', 'cloud', 'python3', '/data/desktop_picture.py', 'webnt', '/data/out/edge.png', '--settle', '0', '--wait', '10', '--run', 'taskkill.exe\t/f\t/im\tmsedge.exe');
    await context.close();
  }
} finally {
  await browser.close();
}
process.exit(failed);
