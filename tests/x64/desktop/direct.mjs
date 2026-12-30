// The look at a direct way (direct.py) with a real browser's WebRTC, in one network; the public servers are made here.
//   node tests/x64/desktop/direct.mjs [folder that has node_modules/playwright [folder for pictures]]
import {strict as assert} from 'node:assert';
import {spawn} from 'node:child_process';
import dgram from 'node:dgram';
import {createRequire} from 'node:module';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const {chromium} = createRequire(path.resolve(process.argv[2] ?? '.', 'x.js'))('playwright');
// Says from where it was asked, as RFC 8489 wants it, after so many ms; or nothing. The browser takes no server on 127.0.0.1.
const server = async (answers, after) => {
  const socket = dgram.createSocket('udp4');
  socket.on('message', (data, {address, port}) => {
    if (!answers) return;
    const mapped = Buffer.alloc(12);
    mapped.writeUInt16BE(0x20, 0), mapped.writeUInt16BE(8, 2), mapped.writeUInt8(1, 5), mapped.writeUInt16BE(port ^ 0x2112, 6);
    address.split('.').forEach((n, i) => mapped.writeUInt8(n ^ [0x21, 0x12, 0xA4, 0x42][i], 8 + i));
    const head = Buffer.from(data.subarray(0, 20));
    head.writeUInt16BE(0x0101, 0), head.writeUInt16BE(12, 2);
    setTimeout(() => socket.send(Buffer.concat([head, mapped]), port, address), after);
  });
  await new Promise(done => socket.bind(0, done));
  return socket;
};
const own = (await import('node:os')).networkInterfaces(), ip = Object.values(own).flat().find(a => a.family === 'IPv4' && !a.internal)?.address;
assert.ok(ip, 'this computer has a network');

const browser = await chromium.launch(), sockets = [], gateways = [];
try {
  // Late: they have reached each other before the browser is told its address.
  for (const [answers, after] of [[true, 0], [true, 300], [false, 0]]) {
    const two = [await server(answers, after), await server(answers, after)];
    sockets.push(...two);
    const port = 26000 + Math.floor(Math.random() * 3000);
    gateways.push(spawn('python3', [path.join(here, '../../../web/desktop/gateway.py'), 'nobody', '--port', port],
                        {env: {...process.env, WEBNT_PASSWORD: 'right & proper', WEBNT_STUN: two.map(s => `${ip}:${s.address().port}`).join()}, stdio: 'inherit'}));
    const url = `http://127.0.0.1:${port}`, page = await (await browser.newContext({locale: 'zh-CN', deviceScaleFactor: process.argv[3] ? 2 : 1})).newPage();
    page.on('pageerror', e => { throw e; });
    for (let i = 0; ; ++i) {
      try { assert.equal((await page.goto(`${url}/direct`)).status(), 401); break; } catch (e) { if (i > 40) throw e; await new Promise(go => setTimeout(go, 100)); }
    }
    await page.goto(url);
    await page.fill('input[type=password]', 'right & proper');
    await Promise.all([page.waitForNavigation(), page.keyboard.press('Enter')]);
    await page.goto(`${url}/direct`);
    assert.equal(new URL(page.url()).pathname, '/settings', 'what was a page is a dialog of the settings');
    await page.click('#direct');
    if (process.argv[3]) await page.waitForTimeout(1500), await page.screenshot({path: path.join(process.argv[3], 'direct-looks.png')});
    await page.waitForSelector('#direct-found[data-result]', {timeout: 40000});
    const r = JSON.parse(await page.getAttribute('#direct-found', 'data-result'));
    console.log(await page.textContent('#direct-said'), JSON.stringify(r));
    if (process.argv[3]) await page.waitForTimeout(500), await page.screenshot({path: path.join(process.argv[3], `direct-${answers}.png`)});
    if (!answers) {  // closed while it looks, and opened again
      await page.click('[data-template-part=PrimaryButton]');
      await page.waitForSelector('#direct-found:not([data-result])');
      await page.click('[data-template-part=CloseButton]');
      await page.waitForSelector('#direct-found', {state: 'detached'});
      await page.click('#direct');
      await page.waitForSelector('#direct-found:not([data-result])');
    }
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
