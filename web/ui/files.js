// The shared folder, Downloads of the user in Windows (web/desktop/files.py): what is under way to it and from it. That goes on whatever the ball shows.
import {reactive, ref} from 'vue';
const {webntText: text} = window;

export const moving = reactive([]);   // {id, name, up, size, done, rate, said, failed, ended, stop}
export const changed = ref(0);        // goes up whenever something new is in the folder
let ids = 0;
const wait = ms => new Promise(done => setTimeout(done, ms));

export const amount = n => {
  for (const [unit, digits] of [['B', 0], ['KB', 0], ['MB', 1], ['GB', 2]]) {
    if (n < 1000 || unit === 'GB') return `${n.toFixed(digits)} ${unit}`;
    n /= 1024;
  }
};
const query = what => new URLSearchParams(what).toString();
export async function list(path) {
  const answer = await fetch(`/files/list?${query({path})}`, {cache: 'no-store'});
  if (!answer.ok) throw new Error(answer.status);
  return answer.json();
}

function begin(name, up, size) {
  moving.unshift({id: ++ids, name, up, size, done: 0, rate: 0, said: '', failed: false, ended: false, stop: null});
  const one = moving[0];
  let before = 0, then = performance.now();
  one.timer = setInterval(() => {
    const now = performance.now(), rate = Math.max(0, one.done - before) * 1000 / (now - then);
    one.rate = one.rate ? one.rate * 0.6 + rate * 0.4 : rate;
    before = one.done, then = now;
  }, 1000);
  return one;
}
function end(one, said, failed = false) {
  clearInterval(one.timer);
  Object.assign(one, {said, failed, ended: true, stop: null});
}
export const forget = one => { moving.splice(moving.findIndex(m => m.id === one.id), 1); };
// Whether something would be lost if the page began anew. desktop.js asks.
let choosing = false;
const busy = () => choosing || moving.some(m => !m.ended);
window.webntFiles = {
  get busy() { return busy(); },
  async idle() { while (busy()) await wait(500); },
};
// While the browser shows its own dialog, a phone puts the page away, and what was chosen comes after that.
export function choose(input) {
  choosing = true;
  input.addEventListener('cancel', () => { choosing = false; }, {once: true});
  addEventListener('focus', () => setTimeout(() => { choosing = false; }, 10000), {once: true});  // not all browsers say that nothing was chosen
  input.value = '';
  input.click();
}

// ---- to Windows ----
// So much is on the way that the line is busy, and hardly more: what the user does on the desktop would wait behind it. The server says of each
// piece that it is there. When that takes longer than it did at best, less is sent.
const kPiece = 1 << 15, kFew = 2 * kPiece, kMany = 32 << 20, kLonger = 80;  // bytes; ms
let last = Promise.resolve(), room = 4 * kPiece;
export function send(files, path) {
  choosing = false;
  const WHY = {400: text('This file cannot be taken', '无法接收这个文件'), 401: text('Log in again', '请重新登录'), 404: text('The folder is not there any more', '文件夹已不存在'), 507: text('Not enough space on the server', '服务器空间不足')};
  for (const file of files) {
    const one = begin(file.name, true, file.size);
    const id = [...crypto.getRandomValues(new Uint8Array(16))].map(n => n.toString(16).padStart(2, '0')).join('');
    let socket = null, stopped = false;
    one.said = text('Waiting', '等待中');
    one.stop = () => { stopped = true; socket?.close(); end(one, text('Cancelled', '已取消')); };
    last = last.then(async () => {
      for (let again = 1000; !stopped; again = Math.min(10000, again * 2)) {
        one.said = again > 1000 ? one.said : '';
        const before = one.done, result = await go().catch(error => { console.warn(error); return {unreadable: error}; });
        if (stopped) return;
        if (result.name) {
          one.done = one.size;
          ++changed.value;
          return end(one, result.name === file.name ? text('In the shared folder', '已传到共享文件夹') : text(`Saved as ${result.name}`, `已存为 ${result.name}`));
        }
        if (result.unreadable) return end(one, text('The browser cannot read this file', '浏览器无法读取这个文件'), true);
        // The browser does not say why there is no connection.
        const why = result.no ?? await list(path).then(() => 0, error => [401, 404].includes(+error.message) ? +error.message : 0);
        if (why) return end(one, WHY[why] ?? text(`Failed (${why})`, `失败（${why}）`), true);
        if (one.done > before) again = 1000;
        one.said = text('The connection was lost, going on soon', '连接中断，稍后继续');
        await wait(again);
      }
    });
    const go = () => new Promise((done, fail) => {
      const mine = socket = new WebSocket(`${location.origin.replace(/^http/, 'ws')}/files/put?${query({path, name: file.name, size: file.size, id})}`);
      const sent = [];      // of each piece that has not been said to be there: where it ends, and when it was sent
      let at = -1, there = 0, best = Infinity, held = 0, grows = true, reading = false, heard = performance.now();
      const watch = setInterval(() => { if (performance.now() - heard > 20000) mine.close(), finish({}); }, 1000);
      const finish = result => { clearInterval(watch); mine.onclose = null; mine.close(); done(result); };
      mine.onclose = () => finish({});
      const more = async () => {
        if (reading || at < 0) return;
        reading = true;
        try {
          while (at < file.size && at - there < room && mine.readyState === WebSocket.OPEN) {
            const pieces = await file.slice(at, at + Math.min(1 << 20, Math.max(kPiece, room - (at - there)))).arrayBuffer();
            for (let i = 0; i < pieces.byteLength && mine.readyState === WebSocket.OPEN; i += kPiece) {
              const piece = pieces.slice(i, i + kPiece);
              mine.send(piece);
              at += piece.byteLength;
              sent.push([at, performance.now()]);
            }
          }
        } catch (error) {
          clearInterval(watch);
          mine.onclose = null;
          mine.close();
          fail(error);
        }
        reading = false;
      };
      mine.onmessage = ({data}) => {
        const now = heard = performance.now(), what = data.slice(data.indexOf(' ') + 1);
        if (data.startsWith('name ')) return finish({name: what});
        if (data.startsWith('no ')) return finish({no: +what});
        there = one.done = +what;
        one.said = '';
        if (at < 0) at = there;
        let took = 0;
        while (sent.length && sent[0][0] <= there) took = now - sent.shift()[1];
        if (took) {
          best = Math.min(best + 0.01, took);
          if (took > best + kLonger + best / 4) {
            grows = false;
            if (now > held) room = Math.max(kFew, room * 0.7), held = now + took;
          } else if (at - there > room / 2) {
            room = Math.min(kMany, room + (grows ? kPiece : kPiece * kPiece / room * 2));
          }
        }
        more();
      };
    });
  }
}

// ---- from Windows ----
function save(address, name) {
  const link = Object.assign(document.createElement('a'), {href: address, download: name});
  document.body.append(link);
  link.click();
  link.remove();
}
export const by_tcp = (path, name) => save(`/files/get?${query({path})}`, name);  // the browser shows how far it is, and goes on after an interruption

// Where a file is kept until all of it is there: in the browser's own files, or in memory where it has none.
class Kept {
  static async create(name) {
    const kept = new Kept();
    kept.name = name;
    try {
      const folder = await (await navigator.storage.getDirectory()).getDirectoryHandle('dockernt-files', {create: true});
      for await (const old of folder.keys()) if (Date.now() - parseInt(old) > 6 * 3600e3) await folder.removeEntry(old).catch(() => {});  // what was saved from there before
      kept.file = await folder.getFileHandle(`${Date.now()}-${Math.random().toString(36).slice(2)}`, {create: true});
      kept.to = await kept.file.createWritable();
      kept.folder = folder;
    } catch {
      kept.to = null;
      kept.pieces = [];
    }
    return kept;
  }
  async add(blob) { this.to ? await this.to.write(blob) : this.pieces.push(blob); }
  async save() {
    await this.to?.close();
    const address = URL.createObjectURL(new File([this.to ? await this.file.getFile() : new Blob(this.pieces)], this.name));
    save(address, this.name);
    setTimeout(() => URL.revokeObjectURL(address), 600000);
  }
  async drop() {
    this.pieces = null;
    if (!this.to) return;
    await this.to.abort().catch(() => {});
    await this.folder.removeEntry(this.file.name).catch(() => {});
  }
}

// By WebRTC, which has no limit in a proxy between and may take a shorter way. Where there is no way, or it ends: over TCP.
const kPatience = 15000;  // ms until there is something, or something more
export function by_udp(path, name, size) {
  if (!globalThis.RTCPeerConnection) return by_tcp(path, name);
  const one = begin(name, false, size);
  one.said = text('Looking for a way', '正在连接 UDP');
  let stop;
  const stopped = new Promise((_, fail) => { stop = fail; });
  stopped.catch(() => {});
  one.stop = () => stop('user');
  (async () => {
    const kept = await Kept.create(name);
    const socket = new WebSocket(`${location.origin.replace(/^http/, 'ws')}/files/udp?${query({path})}`);
    let peer = null, heard = performance.now();
    const watch = setInterval(() => { if (performance.now() - heard > kPatience) stop('silent'); }, 1000);
    try {
      await Promise.race([stopped, new Promise((done, fail) => {
        const say = line => { if (socket.readyState === WebSocket.OPEN) socket.send(line); };
        let came = 0, stored = 0, told = 0, all = null, early = [], waiting = [], held = 0, writing = Promise.resolve(), channel;
        const store = () => {
          const blob = new Blob(waiting);
          waiting = [], held = 0;
          writing = writing.then(async () => {
            await kept.add(blob);
            stored += blob.size;
            one.done = stored;
            if (channel.readyState === 'open') channel.send(new BigUint64Array([BigInt(told = stored)]));
            if (stored === all) done();
          }).catch(fail);
        };
        const connect = servers => {
          peer = new RTCPeerConnection({iceServers: servers.map(s => ({urls: `stun:${s}`}))});
          channel = peer.createDataChannel('f', {negotiated: true, id: 0});
          channel.binaryType = 'arraybuffer';
          channel.onmessage = ({data}) => {
            heard = performance.now();
            one.said = '';
            came += data.byteLength;
            waiting.push(data);
            if ((held += data.byteLength) >= 1 << 19 || came === all) store();
          };
          channel.onclose = () => { if (came !== all) fail('closed'); };
          if (all === 0) channel.onopen = store;
          peer.onicecandidate = ({candidate}) => { if (candidate?.candidate) say(`~ c ${JSON.stringify(candidate)}`); };
          if (window.webntWays?.input.chosen === 'relay') say('~ w relay');
          return peer.setLocalDescription().then(() => say(`~ o ${JSON.stringify(peer.localDescription.sdp)}`));
        };
        socket.onclose = () => { if (came !== all) fail('closed'); };
        socket.onmessage = async ({data}) => {
          try {
            if (data.startsWith('size ')) return void (all = one.size = +data.slice(5));
            const kind = data[2], what = data.slice(4);
            if (kind === 's') await connect(what.slice(2).split(',').filter(Boolean));
            else if (kind === 'o') {
              await peer.setRemoteDescription({type: 'answer', sdp: JSON.parse(what)});
              for (const c of early.splice(0)) peer.addIceCandidate(c).catch(() => {});
            } else if (kind === 'c') peer.remoteDescription ? peer.addIceCandidate(JSON.parse(what)).catch(() => {}) : early.push(JSON.parse(what));
          } catch (error) {
            fail(error);
          }
        };
      })]);
      await kept.save();
      end(one, text('Saved', '已下载'));
    } catch (why) {
      await kept.drop();
      if (why === 'user') return end(one, text('Cancelled', '已取消'));
      console.warn('the shared folder over UDP:', why);
      end(one, text('No way over UDP: the browser downloads it over TCP', 'UDP 没连通，已改用 TCP，由浏览器下载'));
      by_tcp(path, name);
    } finally {
      clearInterval(watch);
      socket.onclose = null;
      socket.close();
      peer?.close();
    }
  })();
}

// Files that are dropped on the page, instead of the browser going to them.
export function take_dropped(began) {
  addEventListener('dragover', event => {
    if (![...event.dataTransfer?.types ?? []].includes('Files')) return;
    event.preventDefault();
    event.dataTransfer.dropEffect = 'copy';
  });
  addEventListener('drop', event => {
    if (![...event.dataTransfer?.types ?? []].includes('Files')) return;
    event.preventDefault();
    const files = [...event.dataTransfer.items].filter(i => i.kind === 'file' && !i.webkitGetAsEntry?.()?.isDirectory).map(i => i.getAsFile()).filter(Boolean);
    if (files.length) began(files);
  });
}
