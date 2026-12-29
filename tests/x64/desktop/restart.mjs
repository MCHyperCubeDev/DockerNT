// Restart and Shut down of a real Windows, from its Start menu in the browser: the desktop has to come back.
//   WEBNT_PASSWORD=... node tests/x64/desktop/restart.mjs URL [folder that has node_modules/playwright]
import {createRequire} from 'node:module';
import path from 'node:path';

const [url, tools = '.'] = process.argv.slice(2);
const {chromium} = createRequire(path.resolve(tools, 'x.js'))('playwright');
const browser = await chromium.launch();
try {
  const context = await browser.newContext({viewport: {width: 1280, height: 800}, ignoreHTTPSErrors: true});
  const page = await context.newPage();
  await page.goto(url);
  await page.fill('input[type=password]', process.env.WEBNT_PASSWORD);
  await page.keyboard.press('Enter');
  const there = async () => {
    await page.waitForSelector('#start', {timeout: 180000});
    await page.waitForTimeout(8000);  // the shell is still busy with its start
  };
  const power = async item => {
    await page.click('#start');
    await page.click('#power');
    await page.getByRole('menuitem', {name: item}).click();
  };
  await there();
  let began = Date.now();
  let anew = page.waitForEvent('load', {timeout: 240000});  // the page loads itself again when the server is back
  await power(/Restart|重启/);
  await anew;
  await there();
  console.log(`ok      restarted from the Start menu, after ${Math.round((Date.now() - began) / 1000)} s`);
  await power(/Shut down|关机/);
  await page.waitForSelector('#turn-on', {timeout: 120000});
  began = Date.now();
  anew = page.waitForEvent('load', {timeout: 240000});
  await page.click('#turn-on');
  await anew;
  await there();
  console.log(`ok      shut down, and started again from the page, after ${Math.round((Date.now() - began) / 1000)} s`);
} finally {
  await browser.close();
}
