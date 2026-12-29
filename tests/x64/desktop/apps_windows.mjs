// Each program in a tab of the browser (web/desktop/apps.py), with a real Windows whose desktop is running. Takes pictures.
//   WEBNT_PASSWORD=... node tests/x64/desktop/apps_windows.mjs URL FOLDER [folder that has node_modules/playwright]
import {createRequire} from 'node:module';
import path from 'node:path';

const [url, out, tools = '.'] = process.argv.slice(2);
const {chromium} = createRequire(path.resolve(tools, 'x.js'))('playwright');
const picture = async (page, name) => {  // into the log as well
  await page.screenshot({path: path.join(out, `apps-${name}.png`)});
  const small = await page.screenshot({type: 'jpeg', quality: 60});
  console.log(`[picture apps-${name}]\n${small.toString('base64').replace(/.{1,4000}/g, '$&\n')}[end of apps-${name}]`);
};
const until = async (what, page, test, seconds = 60) => {
  const began = Date.now();
  while (Date.now() - began < seconds * 1000) {
    if (await test()) return console.log(`ok      ${what}, after ${((Date.now() - began) / 1000).toFixed(1)} s`);
    await new Promise(r => setTimeout(r, 200));
  }
  await picture(page, 'failed');
  throw new Error(`${what}; "${await page.title()}" at ${page.url()}: ${await page.evaluate(() => document.getElementById('note')?.textContent)}`);
};
// How much of the tab is white, and how many colours there are in a sample of it.
const look = page => page.evaluate(() => {
  const c = document.getElementById('screen');
  if (!c?.width) return {white: 0, colours: 0, size: ''};
  const d = new Uint32Array(c.getContext('2d').getImageData(0, 0, c.width, c.height).data.buffer), seen = new Set();
  let white = 0, n = 0;
  for (let i = 0; i < d.length; i += 13) ++n, white += d[i] === 0xffffffff, seen.add(d[i]);
  return {white: white / n, colours: seen.size, size: `${c.width}x${c.height}`};
});
const browser = await chromium.launch();
try {
  const context = await browser.newContext({viewport: {width: 1100, height: 700}});
  const list = await context.newPage();
  await list.goto(url);
  await list.fill('input[type=password]', process.env.WEBNT_PASSWORD);
  await list.keyboard.press('Enter');
  await list.waitForSelector('#screen', {state: 'attached'});
  await list.goto(`${url}apps`);
  await until('the programs of the Start menu', list, async () => await list.locator('.grid a').count() > 10, 90);
  await until('the wallpaper', list, () => list.locator('#wallpaper').isVisible());
  await list.waitForTimeout(2000);
  await picture(list, 'list');
  const names = await list.locator('.grid a').allTextContents(), icons = await list.locator('.grid img').count();
  console.log(`${names.length} programs, ${icons} icons: ${names.map(n => n.trim()).join(', ')}`);
  if (icons < names.length * 0.9) throw new Error('programs without an icon');
  const start = async name => (await Promise.all([context.waitForEvent('page'), list.locator('.grid a', {hasText: name}).first().click()]))[0];

  const notepad = await start(/^\s*(Notepad|记事本)\s*$/);
  await until('Notepad fills its tab', notepad, async () => { const l = await look(notepad); return l.white > 0.7 && l.size === '1100x700'; });
  await notepad.waitForTimeout(1500);
  console.log(`"${await notepad.title()}" at ${new URL(notepad.url()).pathname}`);
  // The browser can install both, with the icons that Windows has of them.
  for (const [page, what] of [[list, 'list'], [notepad, 'notepad']])
    await until(`the ${what} can be installed`, page, async () => {
      const cdp = await context.newCDPSession(page), {installabilityErrors} = await cdp.send('Page.getInstallabilityErrors'), {data} = await cdp.send('Page.getAppManifest');
      await cdp.detach();
      const why = installabilityErrors.map(e => e.errorId).filter(e => e !== 'in-incognito'), manifest = JSON.parse(data || '{}');
      console.log(`${manifest.name}: ${manifest.start_url} ${why}`);
      if (why.length || !manifest.icons) return false;
      const icon = await context.newPage();
      await icon.setViewportSize({width: 512, height: 512});
      const answer = await icon.goto(new URL(manifest.icons[1].src, page.url()).href);
      await picture(icon, `installed-${what}`);
      const colours = !answer.ok() ? 0 : await icon.evaluate(async () => {
        const c = new OffscreenCanvas(512, 512).getContext('2d');
        c.drawImage(document.images[0], 0, 0);
        return new Set(new Uint32Array(c.getImageData(0, 0, 512, 512).data.buffer)).size;
      });
      await icon.close();
      console.log(`its icon: ${answer.status()}, ${colours} colours`);
      return colours > 3;
    });
  await notepad.bringToFront();
  await notepad.mouse.click(500, 300);
  await notepad.keyboard.type('Hello from a tab of its own. ', {delay: 40});
  await notepad.waitForTimeout(1500);
  await picture(notepad, 'notepad');
  await notepad.keyboard.press('Alt+F');
  await notepad.waitForTimeout(1500);
  await picture(notepad, 'menu');
  await notepad.keyboard.press('Escape');
  await notepad.keyboard.press('Escape');
  await notepad.keyboard.press('Control+O');
  await notepad.waitForTimeout(6000);
  await picture(notepad, 'dialog');
  await notepad.keyboard.press('Escape');
  await notepad.waitForTimeout(1000);
  await notepad.setViewportSize({width: 800, height: 900});
  await until('and goes on doing so', notepad, async () => { const l = await look(notepad); return l.white > 0.7 && l.size === '800x900'; });

  const explorer = await start(/File Explorer|文件资源管理器/);
  await until('Explorer has a tab', explorer, async () => (await look(explorer)).colours > 100);
  await explorer.waitForTimeout(6000);
  await picture(explorer, 'explorer');
  console.log(`"${await explorer.title()}"`);
  if ((await look(notepad)).white < 0.7) throw new Error('Explorer is in the tab of Notepad');
  const [second] = await Promise.all([context.waitForEvent('page', {timeout: 60000}), explorer.keyboard.press('Control+N')]);
  await until('another window of it, too', second, async () => (await look(second)).colours > 100);
  await second.waitForTimeout(3000);
  await picture(second, 'explorer-second');
  await Promise.all([second.waitForEvent('close', {timeout: 30000}), second.keyboard.press('Alt+F4')]);
  console.log('ok      its tab closes with it');

  await notepad.bringToFront();
  await notepad.keyboard.press('Alt+F4');
  await notepad.waitForTimeout(3000);
  await picture(notepad, 'save');
  if (explorer.isClosed()) throw new Error('what was typed for Notepad went to Explorer, whose other window had just closed');
  await Promise.all([notepad.waitForEvent('close', {timeout: 30000}), notepad.keyboard.press('n')]);
  console.log('ok      Notepad asks in its tab whether to save, and closes');
  await list.bringToFront();
  await picture(list, 'list-open');

  // Another wallpaper, set in Windows: the last of those that come with it.
  const paper = () => list.locator('#wallpaper').getAttribute('style');
  const old = await paper(), prompt = await start(/Command Prompt|命令提示符/);
  await until('a console', prompt, async () => (await look(prompt)).colours > 5);
  await prompt.waitForTimeout(3000);
  await prompt.keyboard.type('for /r C:\\Windows\\Web %f in (*.jpg) do @set f="%f"', {delay: 30});
  await prompt.keyboard.press('Enter');
  await prompt.keyboard.type('pntshell background %f%', {delay: 30});
  await prompt.keyboard.press('Enter');
  await until('another wallpaper is in the list at once', prompt, async () => await paper() !== old);
  await list.bringToFront();
  await list.waitForTimeout(1500);
  await picture(list, 'wallpaper');

  // On a screen with another scale: as sharp as that is, and as large to the eye.
  const id = await list.locator('.grid a', {hasText: /^\s*(Notepad|记事本)\s*$/}).first().getAttribute('href');
  const fine = await (await browser.newContext({viewport: {width: 800, height: 500}, deviceScaleFactor: 2, storageState: await context.storageState()})).newPage();
  await fine.goto(new URL(id, url).href);
  await until('a tab on a screen of 200 %', fine, async () => { const l = await look(fine); return l.white > 0.7 && l.size === '1600x1000'; });
  await fine.waitForTimeout(3000);
  await picture(fine, 'sharp');

  await list.goto(url);
  await until('the whole desktop is there again', list, async () => (await look(list)).colours > 200);
  await list.waitForTimeout(3000);
  await picture(list, 'desktop');
  console.log('PASS: programs of a real Windows, each in a tab');
} finally {
  await browser.close();
}
