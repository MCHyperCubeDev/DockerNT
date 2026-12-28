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
    const seen = [];
    page.on('pageerror', e => seen.push(`error ${e}`));
    page.on('console', m => seen.push(`console ${m.text()}`));
    page.on('response', a => a.status() >= 400 && seen.push(`${a.status()} ${a.url()}`));
    page.on('websocket', s => { seen.push(`opened ${s.url()}`); s.on('socketerror', e => seen.push(`${s.url()}: ${e}`)); s.on('close', () => seen.push(`closed ${s.url()}`)); });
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
    // A processor stands in for the GPU, and it has little time for this.
    let jpeg, canvases, colour, good;
    const began = Date.now();
    do {
      await page.waitForTimeout(1000);
      jpeg = await page.screenshot({path: path.join(out, `edge_${gpu}.jpg`), type: 'jpeg', quality: 60});
      canvases = await page.evaluate(() => document.querySelectorAll('#behind canvas').length);
      colour = await page.evaluate(async data => {
        const image = await createImageBitmap(new Blob([Uint8Array.from(atob(data), c => c.charCodeAt(0))]));
        const c = new OffscreenCanvas(image.width, image.height).getContext('2d');
        c.drawImage(image, 0, 0);
        return [...c.getImageData(640, 500, 1, 1).data].slice(0, 3);
      }, jpeg.toString('base64'));
      good = canvases > 0 === (gpu !== '0') && [0, 192, 64].every((v, i) => Math.abs(v - colour[i]) < 12);
    } while (!good && Date.now() - began < 60000);
    console.log(`${good ? 'PASS' : 'FAIL'}  Edge, gpu=${gpu}: ${canvases} pictures in the browser, the page is ${colour}, after ${Math.round((Date.now() - began) / 1000)} s more`);
    if (!good) {
      failed = 1;
      console.log(seen.join('\n'));
      docker('exec', 'cloud', 'sh', '-c', 'grep -aE "pntgpu|\\[gpu|dxgk|887a|pntd3d|crash|terminating" /data/out/desktop.log | cut -c1-220 | tail -60');
      console.log(`[picture edge_${gpu}]\n${jpeg.toString('base64').replace(/.{4000}/g, '$&\n')}\n[end of edge_${gpu}]`);
    }
    docker('exec', '-e', 'PYTHONPATH=/opt/webnt/web/desktop', 'cloud', 'python3', '/data/desktop_picture.py', 'webnt', '/data/out/edge.png', '--settle', '0', '--wait', '10', '--run', 'taskkill.exe\t/f\t/im\tmsedge.exe');
    await context.close();
  }
} finally {
  await browser.close();
}
process.exit(failed);
