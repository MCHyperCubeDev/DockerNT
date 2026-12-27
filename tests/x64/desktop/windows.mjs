// Opens the desktop of a real Windows in a browser and takes pictures of it.
//   WEBNT_PASSWORD=... node tests/x64/desktop/windows.mjs URL FOLDER [folder that has node_modules/playwright]
import {createRequire} from 'node:module';
import path from 'node:path';

const [url, out, tools = '.'] = process.argv.slice(2);
const {chromium} = createRequire(path.resolve(tools, 'x.js'))('playwright');
// The pictures go into the log as well, so that it alone shows what the browser did.
const picture = async (page, name) => {
  await page.screenshot({path: path.join(out, `${name}.png`)});
  const small = await page.screenshot({type: 'jpeg', quality: 60});
  console.log(`[picture ${name}]\n${small.toString('base64').replace(/.{1,4000}/g, '$&\n')}[end of ${name}]`);
};
const browser = await chromium.launch();
try {
  const page = await browser.newPage({viewport: {width: 1280, height: 800}});
  page.on('console', m => console.log(`[page] ${m.text()}`));
  await page.goto(url);
  await page.fill('input[type=password]', process.env.WEBNT_PASSWORD);
  await page.keyboard.press('Enter');
  await page.waitForSelector('#screen', {state: 'attached'});  // the other page
  // How many colours the busiest line has: the kernel's own background has one or two in a line.
  const colours = () => page.evaluate(() => {
    const c = document.getElementById('screen');
    if (!c?.width) return 0;
    const d = new Uint32Array(c.getContext('2d').getImageData(0, 0, c.width, c.height).data.buffer);
    let most = 0;
    for (let y = 0; y < c.height; y += 7) most = Math.max(most, new Set(d.subarray(y * c.width, (y + 1) * c.width)).size);
    return most;
  });
  let n = 0;
  for (let i = 0; i < 60 && (n = await colours()) < 20; ++i) await page.waitForTimeout(1000);
  await page.waitForTimeout(8000);  // the rest of the desktop
  await picture(page, 'desktop');
  n = await colours();
  console.log(`${n} colours in one line, ${await page.evaluate(() => document.documentElement.dataset.pictures)} pictures, "${await page.textContent('#say')}"`);
  if (n < 20) throw new Error('nothing has drawn a desktop');
  // The desktop is as large as the window, whatever becomes of it.
  for (const [width, height] of [[1600, 900], [820, 1100], [1920, 1080]]) {
    await page.setViewportSize({width, height});
    await page.waitForFunction(([w, h]) => {
      const c = document.getElementById('screen').getBoundingClientRect();
      return Math.abs(c.width - w) < 1 && Math.abs(c.height - h) < 1;
    }, [width, height], {timeout: 15000});
    await page.waitForTimeout(4000);
    await picture(page, `desktop_${width}x${height}`);
  }
  await page.mouse.move(960, 2);
  await page.click('#full');
  await page.waitForFunction(() => document.fullscreenElement);
  await page.waitForFunction(() => {
    const c = document.getElementById('screen').getBoundingClientRect();
    return Math.abs(c.width - innerWidth) < 1 && Math.abs(c.height - innerHeight) < 1;
  });
  console.log(`ok      full screen: ${await page.evaluate(() => `${innerWidth}x${innerHeight}`)}`);
  await page.evaluate(() => document.exitFullscreen());
  await page.keyboard.press('Meta');
  await page.waitForTimeout(4000);
  // Icons of what is pinned: without them the row is of one colour. The first time they take a while.
  const pinned = () => page.evaluate(() => {
    const c = document.getElementById('screen'), scale = c.width / c.getBoundingClientRect().width;
    const [x, y, w, h] = [30, innerHeight - 570, 560, 40].map(n => Math.round(n * scale));
    return new Set(new Uint32Array(c.getContext('2d').getImageData(x, y, w, h).data.buffer)).size;
  });
  const began = Date.now();
  while (await pinned() < 100 && Date.now() - began < 60000) await page.waitForTimeout(1000);
  await picture(page, 'start');
  if (await pinned() < 100) throw new Error('the Start menu has no programs');
  console.log(`ok      programs in the Start menu, after ${Math.round((Date.now() - began) / 1000)} s`);
  console.log('PASS: something drew a desktop, and the browser shows it. Look at the pictures.');
} finally {
  await browser.close();
}
