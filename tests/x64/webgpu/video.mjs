// Videos in Edge and Chrome as someone far away sees them, from a small server: whether the window is whole around one, again and
// again, and how evenly its pictures come. The GPU is SwiftShader here, which is outside of the server's limit.
//   DIR=(the installed Windows) CGROUP=(that the desktop is in, or nothing) node video.mjs ADDRESS COOKIE
import {execFileSync, spawn, spawnSync} from 'node:child_process';
import {createRequire} from 'node:module';
import fs from 'node:fs';
import net from 'node:net';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..'), dir = process.env.DIR, group = process.env.CGROUP, pages = path.join(dir, 'out/videos');
const [address, cookie] = process.argv.slice(2);
const {chromium} = createRequire(path.join(process.cwd(), 'x.js'))('playwright');
let failed = 0;
const result = (good, what) => { console.log(`${good ? 'PASS' : 'FAIL'}  ${what}`); if (!good) failed = 1; };
const wait = ms => new Promise(r => setTimeout(r, ms));

fs.mkdirSync(pages, {recursive: true});
const ffmpeg = (...a) => execFileSync('ffmpeg', ['-loglevel', 'error', '-y', ...a]);
const film = rate => ['-f', 'lavfi', '-i', `mandelbrot=s=1920x1080:r=${rate}`, '-t', '10', '-pix_fmt', 'yuv420p', '-g', String(rate * 2)];
ffmpeg(...film(30), '-c:v', 'libx264', '-preset', 'veryfast', '-bf', '3', '-b:v', '4M', path.join(pages, 'h264.mp4'));
ffmpeg(...film(60), '-c:v', 'libvpx-vp9', '-b:v', '5M', '-deadline', 'realtime', '-cpu-used', '8', '-row-mt', '1', path.join(pages, 'vp9.webm'));
ffmpeg(...film(30), '-c:v', 'libsvtav1', '-preset', '10', '-b:v', '3M', path.join(pages, 'av1.webm'));
ffmpeg('-f', 'lavfi', '-i', 'mandelbrot=s=640x360:r=60', '-t', '10', '-pix_fmt', 'yuv420p', '-g', '120', '-c:v', 'libvpx-vp9', '-b:v', '1M', '-deadline', 'realtime', '-cpu-used', '8', path.join(pages, 'once.webm'));
ffmpeg('-stream_loop', '29', '-i', path.join(pages, 'once.webm'), '-c', 'copy', path.join(pages, 'small.webm'));  // so long that it does not begin again while it is looked at
const said = '<script>const v = document.querySelector("video"); setInterval(() => { const q = v.getVideoPlaybackQuality(); fetch(`/how?${document.title}&at=${v.currentTime.toFixed(1)}&frames=${q.totalVideoFrames}&dropped=${q.droppedVideoFrames}&ready=${v.readyState}&seen=${document.visibilityState}`); }, 2000)</script>';
for (const file of ['h264.mp4', 'vp9.webm', 'av1.webm', 'small.webm'])
  fs.writeFileSync(path.join(pages, `${file.split('.')[0]}.html`), `<!doctype html><title>Film ${file}</title><body style="margin:0;background:#000"><video src="${file}" autoplay muted loop style="width:100vw;height:100vh"></video>${said}`);
fs.writeFileSync(path.join(pages, 'moves.html'), '<!doctype html><title>Moves</title><body style="margin:0"><style>@keyframes go { to { transform: translateX(600px) } } div { width:90px; height:90px; background:#26a; animation: go 2s linear infinite alternate }</style><div></div>');
fs.writeFileSync(path.join(pages, 'still.html'), '<!doctype html><title>Still</title>');
// A video in a page, captions over it, and something next to it that changes: a program draws only such parts anew.
for (let i = 0; i < 20; ++i) fs.writeFileSync(path.join(pages, `mixed${i}.html`), `<!doctype html><title>Captions ${i}.</title><body style="margin:0;background:${i % 2 ? '#2266aa' : '#22aa66'};font:28px sans-serif">
<video src="${['h264.mp4', 'vp9.webm', 'av1.webm'][i % 3]}" autoplay muted loop style="position:absolute;left:80px;top:60px;width:960px;height:540px"></video>
<div id="over" style="position:absolute;left:300px;top:520px;background:#000c;color:#fff;padding:8px"></div><div id="next" style="position:absolute;left:1200px;top:100px"></div>
<script>let n = 0; setInterval(() => { over.textContent = 'Caption ' + ++n; next.textContent = 'Seen by ' + n * 7; }, 250)</script>${said}`);
const server = spawn('python3', ['-m', 'http.server', '8098', '--bind', '127.0.0.1', '--directory', pages], {stdio: ['ignore', 'ignore', fs.openSync(path.join(dir, 'out/videos.log'), 'w')]});

// The line to the server: each way takes so many milliseconds. An uneven one stands still for a moment again and again, as where
// a packet is lost or on a radio.
let way = 0, uneven = false, still = 0, megabits = 0, free = 0;  // and all that comes shares so many megabits a second
setInterval(() => { if (uneven) still = Date.now() + 60 + Math.random() * 140; }, 400);
const line = net.createServer(near => {
  const far = net.connect(Number(new URL(address).port), '127.0.0.1');
  for (const [from, to] of [[near, far], [far, near]]) {
    let last = Promise.resolve();
    const later = (f, after = 0) => { const at = Math.max(Date.now(), still, after) + way; last = last.then(() => at > Date.now() ? wait(at - Date.now()) : 0).then(f); };
    from.on('data', d => {
      if (megabits && from === far) {
        free = Math.max(free, Date.now()) + d.length * 8e-3 / megabits;
        later(() => to.writable && to.write(d), free);
        if (free - Date.now() > 100) from.pause(), setTimeout(() => from.resume(), free - Date.now() - 100);  // the buffer of a router
      } else later(() => to.writable && to.write(d));
    });
    from.on('close', () => later(() => to.destroy()));
    from.on('error', () => {});
    from.setNoDelay(true);
  }
}).listen(8124, '127.0.0.1');
const seen = 'http://127.0.0.1:8124/';
const cores = n => group && spawnSync('sudo', ['-n', 'tee', `${group}/cpu.max`], {input: n ? `${n * 100000} 100000` : 'max 100000', stdio: ['pipe', 'ignore', 'inherit']});
// Seconds of the processor that each process of the desktop has used.
const used = () => {
  const all = new Map();
  if (group) for (const pid of fs.readFileSync(`${group}/cgroup.procs`, 'utf8').trim().split('\n')) try {
    const stat = fs.readFileSync(`/proc/${pid}/stat`, 'latin1'), t = stat.slice(stat.lastIndexOf(')') + 2).split(' ');
    const line = fs.readFileSync(`/proc/${pid}/cmdline`, 'latin1').replaceAll('\0', ' ');
    all.set(pid, [(Number(t[11]) + Number(t[12])) / 100, `${line.match(/[^\\/ ]*\.(exe|py)|pntgpu|pntpicture/i)?.[0] ?? line.slice(0, 40)} ${line.match(/--type=\S+/)?.[0] ?? ''} ${line.match(/--utility-sub-type=\S+/)?.[0] ?? ''}`]);
  } catch {}
  return all;
};

const browser = await chromium.launch({channel: 'chromium', args: [
  '--use-gl=angle', '--use-angle=swiftshader', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-features=Vulkan',
  '--enable-unsafe-webgpu', '--enable-unsafe-swiftshader', '--disable-dev-shm-usage']});
const color = (png, x, y) => [...execFileSync('ffmpeg', ['-loglevel', 'error', '-i', '-', '-vf', `crop=1:1:${x}:${y}`, '-pix_fmt', 'rgb24', '-f', 'rawvideo', '-'], {input: png})];
const log = path.join(dir, 'out/desktop.log'), size = () => fs.statSync(log).size;
const programs = {
  Edge: 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe',
  Chrome: 'C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe',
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
const table = [];
// A small video on a small screen, which SwiftShader can draw 60 times a second: so it is seen what the line does.
const uneven_line = async () => {
  const context = await browser.newContext({viewport: {width: 800, height: 450}});
  await context.addCookies([{name: 'webnt', value: cookie, url: seen}]);
  const page = await context.newPage();
  let presents = new Map(), answers = [];  // how long the server's answers take, as those to keys do
  page.on('websocket', s => s.url().includes('/gpu/') || s.on('framereceived', async ({payload}) => {
    if (typeof payload === 'string' && payload.startsWith('e ')) answers.push(await page.evaluate(() => performance.now()).catch(() => 0) - Number(payload.split(' ')[1]));
    if (typeof payload === 'string' && payload.startsWith('k ')) presents.set(payload.split(' ')[2], [...presents.get(payload.split(' ')[2]) ?? [], performance.now()]);
  }));
  await page.goto(`${seen}?gpu=any`);
  await page.waitForFunction(() => Number(document.documentElement.dataset.pictures) > 0, null, {timeout: 60000});
  const run = (...what) => spawnSync('python3', [path.join(root, 'scripts/desktop_picture.py'), 'test', path.join(dir, 'out/traffic.png'), '--size', '800x450', '--settle', '0', '--wait', '1', '--run', what.join('\t')], {stdio: 'ignore'});
  // For now: what is slow when the pictures of a video come at once.
  const watch = async () => {
    for (const w of page.workers().filter(w => w.url().includes('gpu.js'))) await w.evaluate(() => {
      const g = self.gpu;
      if (!g || g.watched) return;
      g.watched = {done: [], came: [], took: [], ran: []};
      const {watched} = g, q = g.device.queue, submit = q.submit.bind(q), take = g.take.bind(g), came = g.pace.came.bind(g.pace), run = g.run.bind(g);
      q.submit = list => { submit(list); const t = performance.now(); q.onSubmittedWorkDone().then(() => watched.done.push([t, performance.now() - t])); };
      g.take = m => { watched.took.push(performance.now()); take(m); };
      g.run = (...a) => { const t = performance.now(), r = run(...a); watched.ran.push([t, performance.now() - t]); return r; };
      g.pace.came = (when, now) => { const due = came(when, now); watched.came.push([now, now - when, due - now]); return due; };
    });
  };
  const why = async name => {
    const all = await Promise.all(page.workers().filter(w => w.url().includes('gpu.js')).map(w => w.evaluate(() => {
      const g = self.gpu, now = performance.now(), from = now - 10000;
      if (!g?.watched) return {n: 0};
      const {done, came, took, ran} = g.watched, times = g.times.filter(t => t > from), late = came.filter(c => c[0] > from), least = Math.min(...late.map(c => c[1]));
      const sum = a => a.reduce((x, y) => x + y, 0), mid = a => a.sort((x, y) => x - y)[a.length >> 1];
      const gaps = times.slice(1).map((t, i) => [times[i], t]).filter(([a, b]) => b - a > 60).map(([a, b]) => ({
        gap: Math.round(b - a),
        gpu: Math.round(Math.max(0, ...done.filter(d => d[0] < b && d[0] + d[1] > a).map(d => d[1]))),  // the longest that a submission took
        script: Math.round(sum(ran.filter(r => r[0] >= a - 5 && r[0] < b).map(r => r[1]))),
        messages: took.filter(t => t >= a && t < b).length,
        ready: late.filter(c => c[0] >= a && c[0] < b).length,
        over: Math.round(Math.max(0, ...late.filter(c => c[0] >= a && c[0] <= b + 5 && c[2] > -1e9).map(c => -c[2])))}));  // ms after it was due that one was ready
      return {n: times.length, gaps, gpu: Math.round(mid(done.filter(d => d[0] > from).map(d => d[1]))), latest: late.map(c => Math.round(c[1] - least)).sort((a, b) => b - a).slice(0, 12), messages: took.filter(t => t > from).length, wait: Math.round(g.pace.wait), presents: late.length};
    })));
    console.log(`why ${process.env.WHY} ${name}: ${JSON.stringify(all.sort((a, b) => b.n - a.n)[0])}`);
  };
  for (const [file, what] of [['small.html', 'a video']]) {
    run(programs.Edge, '--no-first-run', '--no-default-browser-check', '--start-maximized', '--user-data-dir=C:\\Users\\Public\\Edgesmall', `http://127.0.0.1:8098/${file}`);
    await wait(20000);
    // When the page has shown them, which is not when they came (pace.js): the gaps of ten seconds.
    const shown = async (paced, ms) => {
      const workers = page.workers().filter(w => w.url().includes('gpu.js'));
      for (const w of workers) await w.evaluate(paced => { Pace.kMost = paced ? 250 : 0; }, paced);
      await wait(ms);
      const all = await Promise.all(workers.map(w => w.evaluate(() => { const now = performance.now(); return {times: self.gpu?.times.filter(t => t > now - 10000) ?? [], wait: self.gpu?.pace.wait}; })));
      const {times, wait: waits} = all.sort((a, b) => b.times.length - a.times.length)[0];
      const gaps = times.slice(1).map((t, i) => t - times[i]).sort((a, b) => b - a);
      return {rate: times.length / 10, long: gaps.filter(g => g > 60).length, gaps: gaps.slice(0, 4).map(g => Math.round(g)), waits: Math.round(waits)};
    };
    // What the machine itself cannot do, on a line that is even: SwiftShader is too slow for some pictures where the processor is.
    way = 2;
    await wait(5000);
    await watch();
    const machine = await shown(true, 11000);
    console.log(`      over an even line: ${JSON.stringify(machine)}`);
    await why('even line');
    for (const [far, most] of [[2, 0], [200, 0]]) {
      way = far, uneven = true, megabits = most;
      await wait(15000);
      presents = new Map(), answers = [];
      const began = performance.now();
      await wait(10000);
      const all = [...presents.values()].sort((a, b) => b.length - a.length)[0] ?? [], rate = all.length / (performance.now() - began) * 1000;
      const gaps = all.slice(1).map((t, i) => t - all[i]).sort((a, b) => b - a);
      answers.sort((a, b) => a - b);
      result(rate > 45, `Edge shows ${what} with ${rate.toFixed(1)} pictures a second over an uneven line, ${far * 2} ms${most ? ` and ${most} Mbit/s` : ''}; longest gaps ${gaps.slice(0, 4).map(g => g.toFixed(0)).join(', ')} ms; answers after ${answers[answers.length >> 1]?.toFixed(0)} ms`);
      const even = await shown(true, 0);
      await why(`uneven, ${far * 2} ms`);
      const without = await shown(false, 11000);
      await shown(true, 0);
      result(even.long <= machine.long + Math.max(3, (without.long - machine.long) / 3), `they are shown evenly: ${even.long} gaps over 60 ms in ten seconds, without pace.js ${without.long}, over an even line ${machine.long}: ${JSON.stringify({even, without})}`);
    }
    way = 0, uneven = false, megabits = 0;
  }
  console.log(`[picture small]\n${(await page.screenshot({type: 'jpeg', quality: 50})).toString('base64').replace(/.{4000}/g, '$&\n')}\n[end of small]`);
  console.log((fs.readFileSync(path.join(dir, 'out/videos.log'), 'utf8').match(/how\?Film%20small\S+/g) ?? []).slice(-3).join('\n'));
  run('taskkill.exe', '/f', '/im', 'msedge.exe');
  await context.close();
};
try {
  await uneven_line();
  for (const [name, program] of Object.entries({})) {
    cores(0), way = 0;
    const context = await browser.newContext({viewport: {width: 1920, height: 1080}});
    await context.addCookies([{name: 'webnt', value: cookie, url: seen}]);
    const page = await context.newPage();
    let presents = new Map();  // of each surface, when they came
    page.on('websocket', s => s.url().includes('/gpu/') || s.on('framereceived', ({payload}) => {
      if (typeof payload !== 'string' || !payload.startsWith('k ')) return;
      const surface = payload.split(' ')[2];
      presents.set(surface, [...presents.get(surface) ?? [], performance.now()]);
    }));
    page.on('pageerror', e => console.log(`[page] ${e}`));
    await page.goto(`${seen}?gpu=any`);
    await page.waitForFunction(() => Number(document.documentElement.dataset.pictures) > 0, null, {timeout: 60000});
    await wait(2000);
    const open = file => spawnSync('python3', [path.join(root, 'scripts/desktop_picture.py'), 'test', path.join(dir, 'out/traffic.png'), '--size', '1920x1080',
      '--settle', '0', '--wait', '1', '--run', [program, '--no-first-run', '--no-default-browser-check', '--start-maximized',
        `--user-data-dir=C:\\Users\\Public\\${name}video`, `http://127.0.0.1:8098/${file}`].join('\t')], {stdio: 'ignore'});
    const close = () => spawnSync('python3', [path.join(root, 'scripts/desktop_picture.py'), 'test', path.join(dir, 'out/traffic.png'), '--size', '1920x1080', '--settle', '0', '--wait', '3',
      '--run', `taskkill.exe\t/f\t/im\t${path.win32.basename(program)}`], {stdio: 'ignore'});
    const picture = async what => console.log(`[picture ${what}]\n${(await page.screenshot({type: 'jpeg', quality: 50})).toString('base64').replace(/.{4000}/g, '$&\n')}\n[end of ${what}]`);
    const whole = async i => {
      const png = await page.screenshot();
      return [[1600, 600], [1800, 900], [300, 900], [1150, 400]].map(([x, y]) => color(png, x, y)).every(c => [0x22, ...i % 2 ? [0x66, 0xaa] : [0xaa, 0x66]].every((v, i) => Math.abs(v - c[i]) < 6));
    };
    for (const [few, far] of [[1.25, 250], [0, 0]]) {
      cores(0), way = 0, close();
      open('still.html');  // it starts with all there is: that is not what is looked at here
      await wait(15000);
      cores(few), way = far;
      let good = 0;
      const times = [];
      for (let i = 0; i < 4; ++i) {
        const from = size(), began = Date.now();
        open(`mixed${i}.html`);
        let is = false;
        while (!(is = await whole(i)) && Date.now() - began < 60000) await wait(500);
        times.push(((Date.now() - began) / 1000).toFixed(0));
        if (is) await wait(3000), is = await whole(i);  // and it stays
        good += is;
        if (is) continue;
        await picture(`${name}_${few}_${i}`);
        await unseen(name, from, page);
      }
      result(good === 4, `${name} shows what is around a video with captions, ${good} of 4 times, after ${times.join(', ')} s; ${few || 'all'} cores, ${far * 2} ms away`);
      if (name === 'Edge') for (const file of ['h264.mp4', 'vp9.webm', 'av1.webm']) {
        open(`${file.split('.')[0]}.html`);
        await wait(few ? 25000 : 10000);
        const from = size(), before = used(), began = performance.now();
        presents = new Map();
        await wait(10000);
        const time = (performance.now() - began) / 1000, after = used(), all = [...presents.values()].sort((a, b) => b.length - a.length)[0] ?? [];
        const gaps = all.slice(1).map((t, i) => t - all[i]).sort((a, b) => a - b), at = q => (gaps[Math.floor(gaps.length * q)] ?? 0).toFixed(0);
        const video = [...fs.readFileSync(log).subarray(from).toString('latin1').matchAll(/\[traffic\].*? video (\d+), sent (\d+)/g)].reduce((a, m) => [a[0] + Number(m[1]), a[1] + Number(m[2])], [0, 0]);
        table.push(`${name} ${file.padEnd(9)} ${few || 'all'} cores, ${far * 2} ms: ${(all.length / time).toFixed(1)} pictures a second, gaps ${at(.5)} ms, 95% ${at(.95)}, most ${at(.999)}; video ${(video[0] * 8e-6 / time).toFixed(1)}, sent ${(video[1] * 8e-6 / time).toFixed(1)} Mbit/s`);
        const spent = [...after].map(([pid, [s, what]]) => [(s - (before.get(pid)?.[0] ?? 0)) / time, what]).sort((a, b) => b[0] - a[0]);
        table.push(`    cores used: ${spent.reduce((a, s) => a + s[0], 0).toFixed(2)}: ${spent.slice(0, 7).map(([s, what]) => `${s.toFixed(2)} ${what.trim()}`).join('; ')}`);
        table.push(...(fs.readFileSync(path.join(dir, 'out/videos.log'), 'utf8').match(new RegExp(`how\\?Film%20${file}\\S+visible`, 'g')) ?? []).slice(-2).map(l => '    ' + l));
        console.log(table.slice(-4).join('\n'));
        await picture(`${name}_${few}_${file.split('.')[0]}`);
      }
    }
    cores(0);
    close();
    await context.close();
  }
} finally {
  cores(0);
  await browser.close();
  server.kill();
  line.close();
  console.log(`[table]\n${table.join('\n')}`);
}
process.exit(failed);
