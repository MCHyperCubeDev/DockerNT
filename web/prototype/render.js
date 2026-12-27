const $ = id => document.getElementById(id);
const load = async (url,embedded) => {
  if (embedded) return Uint8Array.from(atob(embedded), c=>c.charCodeAt(0)).buffer;
  const r=await fetch(url,{cache:'no-store'}); if(!r.ok) throw Error(`${url}: ${r.status}`); return r.arrayBuffer();
};
const decode = async (bytes,wasmBytes) => {
  if(bytes.byteLength>5136) throw Error('Oversized WNT1 packet');
  const {instance}=await WebAssembly.instantiate(wasmBytes);
  new Uint8Array(instance.exports.memory.buffer).set(new Uint8Array(bytes));
  const n=instance.exports.validate(bytes.byteLength); if(n<0) throw Error('WASM rejected WNT1 packet');
  const v=new DataView(instance.exports.memory.buffer,0,bytes.byteLength),width=v.getUint32(4,true),height=v.getUint32(8,true),rects=[];
  for(let i=0;i<n;i++){const p=16+i*20;rects.push({x:v.getUint32(p,true),y:v.getUint32(p+4,true),w:v.getUint32(p+8,true),h:v.getUint32(p+12,true),color:[0,1,2,3].map(k=>v.getUint8(p+16+k))});}
  return {width,height,rects,bytes:bytes.byteLength};
};
const expectedAt=(p,x,y)=>{let result=[0,0,0,255];for(const r of p.rects) if(x>=r.x&&x<r.x+r.w&&y>=r.y&&y<r.y+r.h) result=r.color;return result;};
const points=p=>[[0,0],[Math.floor(p.width*.1875),Math.floor(p.height*.275)],[Math.floor(p.width*.5),Math.floor(p.height*.5)]];
const match=(a,b)=>a.every((v,i)=>Math.abs(v-b[i])<=1);
function canvas2d(canvas,p){const ctx=canvas.getContext('2d');for(const r of p.rects){const [red,g,b,a]=r.color;ctx.fillStyle=`rgba(${red},${g},${b},${a/255})`;ctx.fillRect(r.x,r.y,r.w,r.h);}const verified=points(p).every(([x,y])=>match([...ctx.getImageData(x,y,1,1).data],expectedAt(p,x,y)));if(!verified)throw Error('Canvas pixel validation failed');return {name:'Canvas 2D',detail:'Canvas fallback; pixels verified. No claim of WebGPU hardware execution.'};}
async function gpuRender(canvas,p){
  if(!navigator.gpu) throw Error('WebGPU unavailable in this browser');
  let adapter=await navigator.gpu.requestAdapter();if(!adapter)adapter=await navigator.gpu.requestAdapter({forceFallbackAdapter:true});if(!adapter)throw Error('No WebGPU adapter available');
  const device=await adapter.requestDevice();const context=canvas.getContext('webgpu');if(!context)throw Error('WebGPU canvas context unavailable');
  const format=navigator.gpu.getPreferredCanvasFormat();context.configure({device,format,alphaMode:'opaque',usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
  const shader=device.createShaderModule({code:`struct VOut { @builtin(position) pos:vec4f,@location(0) color:vec4f };
  @vertex fn vs(@location(0) pos:vec2f,@location(1) color:vec4f)->VOut{var o:VOut;o.pos=vec4f(pos,0,1);o.color=color;return o;}
  @fragment fn fs(v:VOut)->@location(0) vec4f {return v.color;}`});
  const pipeline=await device.createRenderPipelineAsync({layout:'auto',vertex:{module:shader,entryPoint:'vs',buffers:[{arrayStride:24,attributes:[{shaderLocation:0,offset:0,format:'float32x2'},{shaderLocation:1,offset:8,format:'float32x4'}]}]},fragment:{module:shader,entryPoint:'fs',targets:[{format}]},primitive:{topology:'triangle-list'}});
  const vertices=[];for(const r of p.rects){const x=2*r.x/p.width-1,x2=2*(r.x+r.w)/p.width-1,y=1-2*r.y/p.height,y2=1-2*(r.y+r.h)/p.height,c=r.color.map(v=>v/255);for(const [a,b] of [[x,y],[x2,y],[x,y2],[x,y2],[x2,y],[x2,y2]])vertices.push(a,b,...c);}
  const data=new Float32Array(vertices);const vb=device.createBuffer({size:data.byteLength,usage:GPUBufferUsage.VERTEX|GPUBufferUsage.COPY_DST});device.queue.writeBuffer(vb,0,data);
  const samples=points(p), read=device.createBuffer({size:256*samples.length,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
  const tex=context.getCurrentTexture(),cmd=device.createCommandEncoder();const pass=cmd.beginRenderPass({colorAttachments:[{view:tex.createView(),clearValue:{r:0,g:0,b:0,a:1},loadOp:'clear',storeOp:'store'}]});pass.setPipeline(pipeline);pass.setVertexBuffer(0,vb);pass.draw(data.length/6);pass.end();
  for(let i=0;i<samples.length;i++){const [x,y]=samples[i];cmd.copyTextureToBuffer({texture:tex,origin:{x,y}},{buffer:read,offset:256*i,bytesPerRow:256},{width:1,height:1,depthOrArrayLayers:1});}
  device.queue.submit([cmd.finish()]);await read.mapAsync(GPUMapMode.READ);const pixels=new Uint8Array(read.getMappedRange());
  for(let i=0;i<samples.length;i++){let c=[...pixels.subarray(256*i,256*i+4)];if(format.startsWith('bgra'))c=[c[2],c[1],c[0],c[3]];if(!match(c,expectedAt(p,...samples[i])))throw Error(`WebGPU readback sample ${i} mismatch`);}
  read.unmap();read.destroy();vb.destroy();await device.queue.onSubmittedWorkDone();
  const info=adapter.info||{};const fallback=info.isFallbackAdapter??adapter.isFallbackAdapter;const desc=info.description||info.device||info.vendor||'adapter details unavailable';const software=fallback===true||/swiftshader|software|llvmpipe/i.test(desc);
  return {name:software?'WebGPU (software)':'WebGPU',detail:`WebGPU pixel readback passed (${samples.length} samples). Adapter: ${desc}. ${software?'Software adapter; physical GPU not verified.':'Physical GPU use depends on the browser adapter.'}`};
}
async function start(){
  $('refresh').disabled=true;$('indicator').className='indicator';$('status').textContent='正在验证指令流…';document.body.dataset.ready='false';
  try{
    const embedded=window.WEBNT_CAPTURE||{};
    const [frame,wasm]=await Promise.all([load('./frame.bin',embedded.frame),load('./bridge.wasm',embedded.wasm)]);const packet=await decode(frame,wasm);
    $('wasm').textContent='WASM ✓';$('commands').textContent=String(packet.rects.length);$('source').textContent=`WNT1 · ${packet.bytes.toLocaleString()} bytes · ${embedded.frame?'CAPTURED REPLAY':'CLOUD PE STREAM'}`;
    let canvas=document.createElement('canvas');canvas.id='screen';canvas.width=packet.width;canvas.height=packet.height;$('canvaswrap').replaceChildren(canvas);
    let render;
    try{render=await gpuRender(canvas,packet);}catch(e){console.warn('WebGPU fallback:',e.message);canvas=document.createElement('canvas');canvas.id='screen';canvas.width=packet.width;canvas.height=packet.height;$('canvaswrap').replaceChildren(canvas);render=canvas2d(canvas,packet);render.detail=`${render.detail} Reason: ${e.message}`;}
    $('renderer').textContent=render.name;$('flow-renderer').textContent=render.name;$('indicator').className='indicator ok';$('status').textContent='实测画面 · 像素校验通过';$('detail').textContent=render.detail+(embedded.frame?'\n这是云端实际 PE 指令流的离线重播，不是实时 Windows 桌面。':'');document.body.dataset.ready='true';document.body.dataset.renderer=render.name;
  }catch(e){$('indicator').className='indicator bad';$('status').textContent='渲染失败';$('detail').textContent=e.message;document.body.dataset.ready='error';console.error(e);}
  finally{$('refresh').disabled=false;}
}
$('refresh').addEventListener('click',start);start();
