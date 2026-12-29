// The look at a direct way (direct.py) with a real browser's WebRTC, in one network; the public servers are made here.
//   node tests/x64/desktop/direct.mjs [folder that has node_modules/playwright]
import {strict as assert} from 'node:assert';
import {spawn} from 'node:child_process';
import dgram from 'node:dgram';
import {createRequire} from 'node:module';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const {chromium} = createRequire(path.resolve(process.argv[2] ?? '.', 'x.js'))('playwright');
// Says from where it was asked, as RFC 8489 wants it; or nothing. The browser takes no server on 127.0.0.1.
const server = async answers => {
  const socket = dgram.createSocket('udp4');
  socket.on('message', (data, {address, port}) => {
    if (!answers) return;
    const mapped = Buffer.alloc(12);
    mapped.writeUInt16BE(0x20, 0), mapped.writeUInt16BE(8, 2), mapped.writeUInt8(1, 5), mapped.writeUInt16BE(port ^ 0x2112, 6);
    address.split('.').forEach((n, i) => mapped.writeUInt8(n ^ [0x21, 0x12, 0xA4, 0x42][i], 8 + i));
    const head = Buffer.from(data.subarray(0, 20));
    head.writeUInt16BE(0x0101, 0), head.writeUInt16BE(12, 2);
    socket.send(Buffer.concat([head, mapped]), port, address);
  });
  await new Promise(done => socket.bind(0, done));
  return socket;
};
const own = (await import('node:os')).networkInterfaces(), ip = Object.values(own).flat().find(a => a.family === 'IPv4' && !a.internal)?.address;
assert.ok(ip, 'this computer has a network');

const browser = await chromium.launch(), sockets = [], gateways = [];
try {
  for (const answers of [true, false]) {
    const two = [await server(answers), await server(answers)];
    sockets.push(...two);
    const port = 26000 + Math.floor(Math.random() * 3000);
    gateways.push(spawn('python3', [path.join(here, '../../../web/desktop/gateway.py'), 'nobody', '--port', port],
                        {env: {...process.env, WEBNT_PASSWORD: 'right & proper', WEBNT_STUN: two.map(s => `${ip}:${s.address().port}`).join()}, stdio: 'inherit'}));
    const url = `http://127.0.0.1:${port}`, page = await (await browser.newContext({locale: 'zh-CN'})).newPage();
    page.on('pageerror', e => { throw e; });
    for (let i = 0; ; ++i) {
      try { assert.equal((await page.goto(`${url}/direct`)).status(), 401); break; } catch (e) { if (i > 40) throw e; await new Promise(go => setTimeout(go, 100)); }
    }
    await page.goto(url);
    await page.fill('input[type=password]', 'right & proper');
    await Promise.all([page.waitForNavigation(), page.keyboard.press('Enter')]);
    await page.goto(`${url}/direct`);
    await page.click('#go');
    await page.waitForFunction(() => document.documentElement.dataset.result, null, {timeout: 40000});
    const r = JSON.parse(await page.evaluate(() => document.documentElement.dataset.result));
    console.log(await page.textContent('#result'), JSON.stringify(r));
    assert.equal(r.udp, answers);
    assert.equal(r.phone, answers);
    assert.equal(r.tcp.came, 100);
    if (!answers) continue;
    assert.equal(r.steady, true);
    assert.ok(r.way.came >= 195 && r.way.median < 50, 'packets come and go');
  }
  console.log('PASS: the look at a direct way');
} finally {
  await browser.close();
  gateways.forEach(g => g.kill());
  sockets.forEach(s => s.close());
}
