import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {pathToFileURL} from 'node:url';
const root=path.resolve('build/kernel-x64/gui-test');
const png=await fs.readFile(path.join(root,'winver.png'));
const html=(await fs.readFile('web/desktop/capture.html','utf8')).replace('__FRAME_BASE64__',png.toString('base64'));
const viewer=path.join(root,'WebNT-winver.html');
await fs.writeFile(viewer,html);
const {chromium}=await import(pathToFileURL(path.resolve('build/browser-tool/node_modules/playwright/index.mjs')));
const browser=await chromium.launch({channel:'chromium',headless:true,args:['--use-gl=angle','--use-angle=swiftshader','--use-vulkan=swiftshader','--use-webgpu-adapter=swiftshader','--enable-features=Vulkan','--disable-vulkan-surface','--enable-unsafe-webgpu','--enable-unsafe-swiftshader','--disable-dev-shm-usage']});
try{
 const page=await browser.newPage({viewport:{width:1100,height:850},deviceScaleFactor:1});
 page.on('pageerror',e=>console.error(e.message));
 await page.goto(pathToFileURL(viewer).href);
 await page.waitForFunction(()=>['true','error'].includes(document.body.dataset.ready),{},{timeout:30000});
 const state=await page.evaluate(()=>({ready:document.body.dataset.ready,status:document.querySelector('#status').textContent}));
 console.log(JSON.stringify(state));
 assert.equal(state.ready,'true');
 assert.match(state.status,/GPU readback passed/);
 const capture=await page.screenshot({path:path.join(root,'WebNT-winver-browser.png'),fullPage:true});
 const encoded=capture.toString('base64');
 if(encoded.length<=180000)console.log('WINVER_BROWSER_PNG_BASE64='+encoded);
 console.log('PASS: browser WebGPU displayed the genuine Windows compositor frame (all RGB pixels compared)');
}finally{await browser.close()}
