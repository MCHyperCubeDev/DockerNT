// How many bytes a second the server sends while Edge and Chrome are used: with the browser's GPU (packed), and with pictures of
// what the processor drew. The GPU is SwiftShader here, so this says nothing about speed.
//   DIR=(the installed Windows) node traffic.mjs ADDRESS COOKIE       started in the folder that has node_modules/playwright
import {execFileSync, spawn, spawnSync} from 'node:child_process';
import {createRequire} from 'node:module';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..'), dir = process.env.DIR, pages = path.join(dir, 'out/pages');
const [address, cookie] = process.argv.slice(2);
const {chromium} = createRequire(path.join(process.cwd(), 'x.js'))('playwright');
let failed = 0;
const result = (good, what) => { console.log(`${good ? 'PASS' : 'FAIL'}  ${what}`); if (!good) failed = 1; };
const wait = ms => new Promise(r => setTimeout(r, ms));

// The pages, served from here: an article with pictures, another one, and a video that changes everywhere.
fs.mkdirSync(pages, {recursive: true});
const words = 'the browser draws what a program asks for and nothing comes back while people read slowly through long texts about mountains rivers and old machines'.split(' ');
const article = (title, seed) => {
  let n = seed;
  const next = m => (n = (n * 1103515245 + 12345) & 0x7fffffff) % m;
  const text = c => Array.from({length: c}, () => words[next(words.length)]).join(' ');
  return `<!doctype html><title>${title}</title><body style="font:17px/1.6 Georgia,serif;max-width:900px;margin:2em auto"><h1>${title}</h1>` +
    Array.from({length: 40}, (_, i) => `<h2>${text(4)}</h2><p>${text(110)}</p>` + (i % 4 ? '' : `<img src="${seed}-${i / 4}.jpg" width="800" height="450">`)).join('');
};
fs.writeFileSync(path.join(pages, 'one.html'), article('First article', 7));
fs.writeFileSync(path.join(pages, 'two.html'), article('Second article', 11));
fs.writeFileSync(path.join(pages, 'video.html'), '<!doctype html><title>Moving video</title><body style="margin:0;background:#000"><video src="video.mp4" autoplay muted loop style="width:100vw;height:100vh"></video>' +
  // How it goes, into the server's log.
  '<script>const v = document.querySelector("video"); setInterval(() => { const q = v.getVideoPlaybackQuality(); fetch(`/how?at=${v.currentTime.toFixed(1)}&frames=${q.totalVideoFrames}&dropped=${q.droppedVideoFrames}&ready=${v.readyState}&loading=${v.networkState}&paused=${v.paused}&loaded=${v.buffered.length ? v.buffered.end(0).toFixed(1) : 0}&seen=${document.visibilityState}&error=${v.error?.message ?? ""}`); }, 2000)</script>');
const ffmpeg = (...a) => execFileSync('ffmpeg', ['-loglevel', 'error', '-y', ...a]);
for (const seed of [7, 11]) for (let i = 0; i < 10; ++i)
  ffmpeg('-f', 'lavfi', '-i', `mandelbrot=s=800x450:start_scale=${3 / (1 + i * 3)}:start_x=${-0.74 - seed / 1000}`, '-frames:v', '1', path.join(pages, `${seed}-${i}.jpg`));
ffmpeg('-f', 'lavfi', '-i', 'mandelbrot=s=1920x1080:r=30', '-t', '8', '-c:v', 'libx264', '-preset', 'veryfast', '-bf', '3', '-b:v', '4M', '-pix_fmt', 'yuv420p', '-g', '30', path.join(pages, 'video.mp4'));
// The same as VP9. The browser decodes both for them (web/desktop/gpu.js).
fs.writeFileSync(path.join(pages, 'vp9.html'), fs.readFileSync(path.join(pages, 'video.html'), 'utf8').replace('Moving video', 'Moving VP9').replace('video.mp4', 'video.webm'));
ffmpeg('-i', path.join(pages, 'video.mp4'), '-c:v', 'libvpx-vp9', '-b:v', '4M', '-deadline', 'realtime', '-cpu-used', '8', '-row-mt', '1', '-auto-alt-ref', '1', '-lag-in-frames', '16', '-pix_fmt', 'yuv420p', path.join(pages, 'video.webm'));
// A page with a video in it, captions over that, and something next to it that changes: a program draws only such parts anew.
fs.writeFileSync(path.join(pages, 'mixed.html'), `<!doctype html><title>Video with captions</title><body style="margin:0;background:#22aa66;font:28px sans-serif">
<video src="video.mp4" autoplay muted loop style="position:absolute;left:80px;top:60px;width:960px;height:540px"></video>
<div id="over" style="position:absolute;left:300px;top:520px;background:#000c;color:#fff;padding:8px"></div><div id="next" style="position:absolute;left:1200px;top:100px"></div>
<script>let n = 0; setInterval(() => { over.textContent = 'Caption ' + ++n; next.textContent = 'Seen by ' + n * 7; }, 250)</script>`);
const server = spawn('python3', ['-m', 'http.server', '8099', '--bind', '127.0.0.1', '--directory', pages], {stdio: ['ignore', 'ignore', fs.openSync(path.join(dir, 'out/pages.log'), 'w')]});

const browser = await chromium.launch({channel: 'chromium', args: [
  '--use-gl=angle', '--use-angle=swiftshader', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-features=Vulkan',
  '--enable-unsafe-webgpu', '--enable-unsafe-swiftshader', '--disable-dev-shm-usage']});
const small = png => execFileSync('ffmpeg', ['-loglevel', 'error', '-i', '-', '-vf', 'scale=192:108:flags=area', '-pix_fmt', 'gray', '-f', 'rawvideo', '-'], {input: png});
const color = (png, x, y) => [...execFileSync('ffmpeg', ['-loglevel', 'error', '-i', '-', '-vf', `crop=1:1:${x}:${y}`, '-pix_fmt', 'rgb24', '-f', 'rawvideo', '-'], {input: png})];
const difference = (a, b) => a.reduce((sum, v, i) => sum + Math.abs(v - b[i]), 0) / a.length;
const log = path.join(dir, 'out/desktop.log');
const programs = {
  Chrome: 'C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe',
  Edge: 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe',
};
const table = [];
// A video stands still: all that may say why.
const stopped = async (name, gpu, begun, page) => {
  const show = (what, lines) => console.log(`--- ${what}\n` + lines.map(l => '  ' + l.slice(0, 300)).join('\n'));
  show('the kernel', fs.readFileSync(log, 'latin1').slice(begun).split('\n').filter(l => !/\[traffic\]|\[image\]|allocation flags|not supported/.test(l)).slice(-40));
  show('what the page says of it', fs.readFileSync(path.join(dir, 'out/pages.log'), 'utf8').match(/how\?\S+/g)?.slice(-12) ?? []);
  show('the GPU', fs.readFileSync(log, 'latin1').slice(begun).split('\n').filter(l => /\[gpu\]|\[traffic\]|\[dxgk\]/.test(l)).slice(-60));
  show('exceptions', fs.readFileSync(log, 'latin1').slice(begun).split('\n').filter(l => /\[exception\]/.test(l)).slice(-40));
  const told = path.join(dir, `rootfs/Users/Public/${name}${gpu}/chrome_debug.log`);
  if (fs.existsSync(told)) show(name, fs.readFileSync(told, 'latin1').split('\n').slice(-150));
  // The reports of what crashed, and where the threads of what did not are.
  const reports = fs.readdirSync(path.join(dir, 'rootfs/Users'), {recursive: true}).filter(f => f.endsWith('.dmp')).map(f => path.join(dir, 'rootfs/Users', f));
  if (reports.length) show('its crashes', spawnSync('python3', [path.join(root, 'scripts/minidump.py'), ...reports], {encoding: 'utf8'}).stdout.split('\n').flatMap(l => l.match(/.{1,280}/g) ?? []));
  else show('its threads', spawnSync('sudo', ['-n', path.join(root, 'scripts/stuck_x64.sh'), path.basename(programs[name].replaceAll('\\', '/'))], {encoding: 'utf8', maxBuffer: 1 << 28}).stdout?.split('\n').slice(0, 1500) ?? []);
  const jpeg = await page.screenshot({type: 'jpeg', quality: 50});
  console.log(`[picture ${name}_stopped]\n${jpeg.toString('base64').replace(/.{4000}/g, '$&\n')}\n[end of ${name}_stopped]`);
  result(false, `${name} plays a video`);
};
// Something of a program is not to be seen: what the page has of its pictures.
const unseen = async (name, begun, page) => {
  const show = (what, lines) => console.log(`--- ${what}\n` + lines.map(l => '  ' + l.slice(0, 400)).join('\n'));
  show('the GPU', fs.readFileSync(log, 'latin1').slice(begun).split('\n').filter(l => /\[gpu\]/.test(l)).slice(-40));
  show('the page', await page.evaluate(() => [JSON.stringify(ahead.windows), ...[...layers].map(([name, l]) => {
    const c = new OffscreenCanvas(8, 8).getContext('2d'), {width, height, parentNode, style} = l.canvas;
    c.drawImage(l.canvas, 0, 0, 8, 8);
    return JSON.stringify({name, state: l.state, clip: l.clip, width, height, in: parentNode?.id, style: style.cssText, colors: [...new Uint32Array(c.getImageData(0, 0, 8, 8).data.buffer)].filter((_, i) => i % 9 === 0).map(n => n.toString(16))});
  })]));
  for (const worker of page.workers().filter(w => w.url().includes('gpu.js'))) show('its worker', await worker.evaluate(() => {
    const g = self.gpu;
    return g ? [`serial ${g.serial}, asked ${JSON.stringify(g.asked.slice(0, 4))} of ${g.asked.length}, failures ${g.failures}`,
      ...[...g.shown].map(([n, s]) => `${n}: ${JSON.stringify({surface: s.surface, old: s.old, looking: s.looking, still: !!s.still, busy: s.panes?.current?.busy(performance.now())})}`),
      ...[...g.surfaces].map(([n, s]) => `surface ${n}: ${s.texture.width}x${s.texture.height} ${s.texture.format}`),
      ...[...g.kept].map(([n, all]) => `picture ${n}: heard ${all.heard}, ${all.map(p => p.serial + (p.seen ? '' : '!')).join(' ')}`)] : ['none'];
  }));
};
try {
  for (const gpu of ['any', '0']) for (const [name, program] of Object.entries(programs)) {
    const context = await browser.newContext({viewport: {width: 1920, height: 1080}});
    await context.addCookies([{name: 'webnt', value: cookie, url: address}]);
    const page = await context.newPage();
    let pictures = 0, pictureBytes = 0, presents = 0;
    page.on('websocket', s => s.url().includes('/gpu/') || s.on('framereceived', ({payload}) => {
      if (typeof payload === 'string') presents += payload.startsWith('k ');
      else if (payload.readUInt16LE(4)) ++pictures, pictureBytes += payload.length;
    }));
    page.on('pageerror', e => console.log(`[page] ${e}`));
    await page.goto(`${address}?gpu=${gpu}`);
    await page.waitForFunction(() => Number(document.documentElement.dataset.pictures) > 0, null, {timeout: 60000});
    await wait(2000);
    const open = (file, title) => spawnSync('python3', [path.join(root, 'scripts/desktop_picture.py'), 'test', path.join(dir, 'out/traffic.png'), '--size', '1920x1080',
      '--settle', '0', '--wait', '90', '--title', title, '--run', [program, '--no-first-run', '--no-default-browser-check', '--start-maximized',
        '--enable-logging', '--vmodule=*d3d*=2,*video*=1,*swap_chain*=2,*overlay*=1,*gpu_process_host*=2,*watchdog*=2', `--user-data-dir=C:\\Users\\Public\\${name}${gpu}`, `http://127.0.0.1:8099/${file}`].join('\t')], {stdio: 'inherit'}).status === 0;
    const measure = async (what, seconds, action) => {
      const from = fs.statSync(log).size, began = Date.now();
      pictures = pictureBytes = presents = 0;
      await action?.();
      await wait(Math.max(0, seconds * 1000 - (Date.now() - began)));
      const time = (Date.now() - began) / 1000, sum = [0, 0, 0, 0, 0, 0];
      for (const m of fs.readFileSync(log).subarray(from).toString('latin1').matchAll(/\[traffic\] (\d+) submissions, commands (\d+), buffers (\d+), textures (\d+), video (\d+), sent (\d+)/g))
        for (let i = 0; i < 6; ++i) sum[i] += Number(m[i + 1]);
      const mbit = b => (b * 8 / 1e6 / time).toFixed(2);
      table.push(`${name.padEnd(7)} ${gpu === '0' ? 'pictures' : 'GPU     '} ${what.padEnd(10)} ${time.toFixed(1)} s: commands ${mbit(sum[1])}, buffers ${mbit(sum[2])}, textures ${mbit(sum[3])}, video ${mbit(sum[4])}, ` +
        `packed ${mbit(sum[5])}; pictures ${mbit(pictureBytes)} Mbit/s; ${(presents / time).toFixed(1)} presents and ${(pictures / time).toFixed(1)} pictures a second`);
      console.log(table.at(-1));
      return {video: sum[4], presents};
    };
    const begun = fs.statSync(log).size;
    let there;
    await measure('start', 20, async () => { there = open('one.html', 'First article'); });
    result(there, `${name} starts, gpu=${gpu}`);
    if (there) {
      await wait(3000);
      await measure('still', 8);
      await page.mouse.move(700, 600);
      await measure('scrolling', 8, async () => { for (let i = 0; i < 32; ++i) await page.mouse.wheel(0, 100), await wait(200); });
      await measure('new page', 6, async () => { open('two.html', 'Second article'); });
      await measure('to video', 6, async () => { open('video.html', 'Moving video'); });
      const avc = await measure('H.264', 10);
      if (gpu !== '0' && !avc.presents) await stopped(name, gpu, begun, page);
      await measure('to VP9', 8, async () => { open('vp9.html', 'Moving VP9'); });
      const vp9 = await measure('VP9', 10);
      if (gpu !== '0' && !vp9.presents) await stopped(name, gpu, begun, page);
      console.log(fs.readFileSync(path.join(dir, 'out/pages.log'), 'utf8').match(/how\?\S+/g)?.slice(-16).join('\n'));
      if (gpu !== '0') for (const [codec, {video}] of [['H.264', avc], ['VP9', vp9]]) result(video > 0, `${name} leaves decoding ${codec} to the browser, ${(video / 1e6).toFixed(1)} MB in 10 seconds`);
      if (gpu !== '0') {
        await measure('to mixed', 8, async () => { open('mixed.html', 'Video with captions'); });
        const mixed = await measure('captions', 8), png = await page.screenshot(), around = [[1600, 600], [1800, 900], [300, 900], [1150, 400]].map(([x, y]) => color(png, x, y));
        const shown = (await page.screenshot({type: 'jpeg', quality: 50})).toString('base64').replace(/.{4000}/g, '$&\n');
        console.log(`[picture ${name}_mixed]\n${shown}\n[end of ${name}_mixed]\n${JSON.stringify(around)}`);
        const right = mixed.video > 0 && around.every(c => [0x22, 0xaa, 0x66].every((v, i) => Math.abs(v - c[i]) < 6));
        result(right, `${name} shows what is around a video with captions`);
        if (!right) await unseen(name, begun, page);
      }
      const jpeg = await page.screenshot({type: 'jpeg', quality: 50});
      console.log(`[picture ${name}_${gpu}]\n${jpeg.toString('base64').replace(/.{4000}/g, '$&\n')}\n[end of ${name}_${gpu}]`);
      result((await page.evaluate(() => document.querySelectorAll('#behind canvas').length) > 0) === (gpu !== '0'), `${name} is drawn ${gpu === '0' ? 'by the processor' : 'by the browser\'s GPU'}`);
    }
    if (there && gpu !== '0') {
      // Every end of the GPU process that is not about the page takes the program nearer to drawing with the processor.
      const ends = fs.readFileSync(log, 'latin1').slice(begun).match(/\[gpu\] the program ends with 0x\w+/g);
      result(!ends, `${name} needs one GPU process until then${ends ? ': ' + ends.join(', ') : ''}`);
      const told = path.join(dir, `rootfs/Users/Public/${name}${gpu}/chrome_debug.log`);
      if (ends && fs.existsSync(told)) console.log(fs.readFileSync(told, 'latin1').split('\n').filter(l => /ERROR|WARNING|FATAL/.test(l)).slice(0, 60).map(l => '  ' + l.slice(0, 300)).join('\n'));
      // The page is loaded again, as when a connection broke; then by a browser without WebGPU. What the program had on the GPU is gone.
      await page.reload();  // while it draws all the time, and reads
      await wait(5000);
      open('one.html', 'First article');
      await wait(4000);
      // What is there when the article has all its pictures: until then it still changes by itself.
      let before = small(await page.screenshot());
      for (let i = 0, same = 0; i < 30 && same < 3; ++i) {
        await wait(1000);
        const now = small(await page.screenshot());
        same = difference(before, now) < 1 ? same + 1 : 0;
        before = now;
      }
      const light = before.reduce((a, b) => a + b, 0) / before.length;
      result(light > 150, `${name} goes on after the page was loaded again during a video, ${light.toFixed(0)} light`);
      for (const [how, query] of [['the page is loaded again', 'any'], ['it is loaded once more', 'any'], ['a browser without WebGPU takes over', '0']]) {
        await page.goto(`${address}?gpu=${query}`);
        const began = Date.now();
        let off = 255, shot;
        do {
          await wait(1000);
          off = difference(before, small(shot = await page.screenshot()));
        } while (off > 4 && Date.now() - began < 45000);
        const canvases = await page.evaluate(() => document.querySelectorAll('#behind canvas').length);
        result(off <= 4, `${name} shows the same after ${how}: ${((Date.now() - began) / 1000).toFixed(0)} s, difference ${off.toFixed(1)}, drawn by the ${canvases ? 'GPU' : 'processor'}`);
        if (query === 'any') result(canvases > 0, `${name} still draws with the GPU then`);
        if (off > 4) console.log(`[picture ${name}_again_${query}]\n${(await page.screenshot({type: 'jpeg', quality: 40})).toString('base64').replace(/.{4000}/g, '$&\n')}\n[end of ${name}_again_${query}]`);
      }
    }
    spawnSync('python3', [path.join(root, 'scripts/desktop_picture.py'), 'test', path.join(dir, 'out/traffic.png'), '--size', '1920x1080', '--settle', '0', '--wait', '3',
      '--run', `taskkill.exe\t/f\t/im\t${path.win32.basename(program)}`], {stdio: 'ignore'});
    await context.close();
  }
} finally {
  await browser.close();
  server.kill();
  console.log(`[table]\n${table.join('\n')}`);
}
process.exit(failed);
