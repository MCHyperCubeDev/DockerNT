import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {pathToFileURL} from 'node:url';
import path from 'node:path';
const playwrightPath=path.resolve('build/browser-tool/node_modules/playwright/index.mjs');
const {chromium}=await import(pathToFileURL(playwrightPath));
const server=spawn('python3',['-m','http.server','18765','--bind','127.0.0.1','--directory','build/web-prototype'],{stdio:'ignore'});
let browser;
try {
 let ready=false;
 for(let i=0;i<40;i++){try{ready=(await fetch('http://127.0.0.1:18765/')).ok;}catch{}if(ready)break;await new Promise(r=>setTimeout(r,100));}
 assert(ready,'prototype server not ready');
 // Use the full Chromium new-headless browser and Chromium's Vulkan/SwiftShader
 // pixel-test switches. This is a controlled local-only software adapter test.
 browser=await chromium.launch({channel:'chromium',headless:true,args:['--use-gl=angle','--use-angle=swiftshader','--use-vulkan=swiftshader','--use-webgpu-adapter=swiftshader','--enable-features=Vulkan','--disable-vulkan-surface','--enable-unsafe-webgpu','--enable-unsafe-swiftshader','--disable-dev-shm-usage']});
 const page=await browser.newPage({viewport:{width:1280,height:1000},deviceScaleFactor:1});
 page.on('console',msg=>{if(msg.type()==='error'||msg.type()==='warning')console.log(msg.type(),msg.text());});
 page.on('pageerror',e=>console.error(e.message));
 await page.goto('http://127.0.0.1:18765/');
 await page.waitForFunction(()=>['true','error'].includes(document.body.dataset.ready),{},{timeout:30000});
 await page.screenshot({path:'build/web-prototype/WebNT-browser-acceptance.png',fullPage:true});
 const state=await page.evaluate(()=>({ready:document.body.dataset.ready,renderer:document.body.dataset.renderer,commands:document.getElementById('commands').textContent,detail:document.getElementById('detail').textContent}));
 console.log(JSON.stringify(state)); assert.equal(state.ready,'true','browser failed to render'); assert.equal(state.commands,'116');
 assert.match(state.renderer,/^WebGPU/,'WebGPU did not render (screenshot may show fallback)');
 assert.match(state.detail,/readback passed/,'actual pixels were not verified by GPU readback');
 await page.getByRole('button',{name:'重新渲染'}).click();
 await page.waitForFunction(()=>document.body.dataset.ready==='true');
 // Also test the portable captured replay, without an HTTP host.
 await page.goto(pathToFileURL(path.resolve('build/web-prototype/WebNT-graphics-demo.html')).href);
 await page.waitForFunction(()=>['true','error'].includes(document.body.dataset.ready));
 assert.equal(await page.locator('body').getAttribute('data-ready'),'true');
 console.log('PASS: browser WebGPU render, pixel readback, refresh, and offline replay');
} finally {if(browser)await browser.close();server.kill();}
