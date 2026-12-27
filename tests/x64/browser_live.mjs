import assert from 'node:assert/strict';
import path from 'node:path';
import {pathToFileURL} from 'node:url';
const {chromium}=await import(pathToFileURL(path.resolve('build/browser-tool/node_modules/playwright/index.mjs')));
const browser=await chromium.launch({channel:'chromium',headless:true,args:['--disable-dev-shm-usage']});
try{
 const page=await browser.newPage({viewport:{width:1100,height:850},deviceScaleFactor:1});
 await page.goto(process.env.WEBNT_TEST_URL);
 await page.waitForFunction(()=>document.body.dataset.ready==='true',{},{timeout:20000});
 const x=Number(process.env.WEBNT_BUTTON_X),y=Number(process.env.WEBNT_BUTTON_Y);
 const screen=page.locator('#screen');
 assert.deepEqual(await screen.evaluate(c=>[c.width,c.height]),[1024,768]);
 const pixel=await screen.evaluate((c,{x,y})=>{
  const data=c.getContext('2d').getImageData(x-12,y-8,24,16).data;
  let dark=0;
  for(let i=0;i<data.length;i+=4)if(Math.max(data[i],data[i+1],data[i+2])<110)dark++;
  return dark;
 },{x,y});
 assert(pixel>0,'real OK button should contain text/border pixels');
 await page.screenshot({path:'build/kernel-x64/live-test/browser-before.png',fullPage:true});
 const [down,up]=await Promise.all([
  page.waitForResponse(r=>r.url().endsWith('/input')&&r.request().postDataJSON()?.buttons===1),
  page.waitForResponse(r=>r.url().endsWith('/input')&&r.request().postDataJSON()?.buttons===0),
  screen.click({position:{x,y}})
 ]);
 assert.equal(down.status(),204);assert.equal(up.status(),204);
 console.log('PASS: browser click POSTs reached isolated live NT input bridge');
 await page.waitForTimeout(400);
 await page.screenshot({path:'build/kernel-x64/live-test/browser-after.png',fullPage:true});
}finally{await browser.close();}
