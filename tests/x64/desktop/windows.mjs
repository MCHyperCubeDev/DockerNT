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
  await page.fill('#password', process.env.WEBNT_PASSWORD);
  await page.click('button');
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
  await page.keyboard.press('Meta');
  await page.waitForTimeout(4000);
  await picture(page, 'start');
  console.log('PASS: something drew a desktop, and the browser shows it. Look at the pictures.');
} finally {
  await browser.close();
}
