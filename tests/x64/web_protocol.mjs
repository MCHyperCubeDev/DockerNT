import fs from 'node:fs';
import assert from 'node:assert/strict';
const root='build/web-prototype/';const {instance}=await WebAssembly.instantiate(fs.readFileSync(root+'bridge.wasm'));const packet=fs.readFileSync(root+'frame.bin');
function verify(packet){new Uint8Array(instance.exports.memory.buffer).set(packet);return instance.exports.validate(packet.length);}
assert.equal(verify(packet),116);const wrong=Buffer.from(packet);wrong[0]=0;assert.equal(verify(wrong),-1);
const bounds=Buffer.from(packet);bounds.writeUInt32LE(9999,16);assert.equal(verify(bounds),-1);assert.equal(verify(packet.subarray(0,packet.length-1)),-1);
console.log('PASS: 116 real native PE drawing commands validated by WASM; malformed and out-of-bounds packets rejected.');
