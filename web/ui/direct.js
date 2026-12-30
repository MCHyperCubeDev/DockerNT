// Whether this browser and the server reach each other with UDP (direct.py).
const {webntText: text} = window;
const kPatience = 14000, kEchoes = 100;
const wait = ms => new Promise(done => setTimeout(done, ms));
const ms = n => n == null ? '–' : `${Math.round(n)} ms`;

// Takes about 20 seconds. signal ends it before.
export async function test(signal) {
  const found = {}, seen = [], echoes = [], silent = new Set();
  const socket = new WebSocket(location.origin.replace(/^http/, 'ws') + '/direct/session');
  signal.addEventListener('abort', () => socket.close());
  const say = what => { if (socket.readyState === WebSocket.OPEN) socket.send(JSON.stringify(what)); };
  let peer = null, tell, measured, asked = false, asked_of = 0;
  const told = new Promise(done => { tell = done; }), all = new Promise(done => { measured = done; });
  const early = [];
  const add = candidate => peer.addIceCandidate({candidate, sdpMid: '0', sdpMLineIndex: 0}).catch(() => {});
  async function connect({name, password, servers}) {
    if (!globalThis.RTCPeerConnection) return;
    peer = new RTCPeerConnection({iceServers: servers.map(s => ({urls: `stun:${s}`}))});
    peer.createDataChannel('');
    const waiting = [];
    let ready = false;
    const pass = ({address, port, protocol, type}) => {
      if (protocol !== 'udp') return;
      if (type === 'srflx') seen.push(`${address} ${port}`);
      say({ip: address, port});
    };
    peer.onicecandidate = ({candidate}) => {
      if (!candidate?.address) return;
      if (ready) pass(candidate); else waiting.push(candidate);
    };
    peer.onicecandidateerror = ({url, errorCode}) => { if (errorCode >= 700) silent.add(url); };
    asked_of = servers.length;
    await peer.setLocalDescription();
    const mine = peer.localDescription.sdp, line = what => mine.match(new RegExp(`a=${what}:(.*)`))[1].trim();
    say({name: line('ice-ufrag'), password: line('ice-pwd')});
    ready = true;
    waiting.forEach(pass);
    await peer.setRemoteDescription({type: 'answer', sdp: ['v=0', 'o=- 1 1 IN IP4 127.0.0.1', 's=-', 't=0 0', 'a=group:BUNDLE 0', 'm=application 9 UDP/DTLS/SCTP webrtc-datachannel',
      'c=IN IP4 0.0.0.0', 'a=mid:0', `a=ice-ufrag:${name}`, `a=ice-pwd:${password}`, `a=fingerprint:sha-256 ${Array(32).fill('00').join(':')}`, 'a=setup:passive', 'a=sctp-port:5000', ''].join('\r\n')});
    asked = true;
    early.forEach(add);
  }
  socket.onmessage = ({data}) => {
    const what = JSON.parse(data);
    if (what.echo != null) echoes.push(performance.now() - what.echo);
    else if (what.name) connect(what).catch(error => { console.warn(error); });
    else if (what.candidate) asked ? add(what.candidate) : early.push(what.candidate);
    else if ('relay' in what) Object.assign(found, what);
    else if ('udp' in what) Object.assign(found, what), tell();
    else if (what.reached) found.reached = true;
    else if (what.sent) Object.assign(found, {way: what}), measured();
  };
  await new Promise((done, fail) => { socket.onopen = done; socket.onerror = () => fail(new Error('no connection')); });
  socket.onclose = () => { tell(); measured(); };
  await Promise.race([Promise.all([told, Promise.race([all, wait(kPatience).then(() => found.reached && Promise.race([all, wait(8000)]))])]), wait(kPatience + 10000)]);
  for (let i = 0; i < kEchoes && !signal.aborted; ++i) say({echo: performance.now()}), await wait(20);  // the same over TCP, by itself
  if (!signal.aborted) await wait(1500);
  peer?.close();
  socket.close();
  echoes.sort((a, b) => a - b);
  // With one answer nobody knows whether others would have seen another port.
  const four = seen.filter(s => !s.includes(':')), numbers = new Set(four.map(s => s.split(' ')[1]));
  // The browser asks no further once they have reached each other: then its answer may never be told.
  return {...found, phone: seen.length > 0 || !!(found.udp && found.way?.came), phone_steady: numbers.size > 1 ? false : four.length && asked_of - silent.size > 1 ? true : null, phone_six: seen.some(s => s.includes(':')), rtc: !!globalThis.RTCPeerConnection,
          tcp: {median: echoes[echoes.length >> 1], slow: echoes[Math.floor((echoes.length - 1) * 0.95)], came: echoes.length}};
}

// In a sentence.
export function said(r) {
  return r.way?.came ? text('They reach each other directly with UDP.', '可以用 UDP 直连。')
    : !r.rtc ? text('This browser has no WebRTC.', '这个浏览器不支持 WebRTC。')
    : !r.udp ? text('The server got no answer over UDP. Its platform does not seem to let UDP out.', '服务器发出的 UDP 没有收到回应，平台很可能不放行 UDP。')
    : !r.phone ? text('This device got no answer over UDP in this network. Try another one.', '这台设备在当前网络里收不到 UDP 回应，请换一个网络再试。')
    : r.relay === 'yes' ? text('They do not reach each other directly. The desktop uses the relay.', '不能直连，桌面会走中转。')
    : text('Both can send UDP, but they do not reach each other.', '两边都能发 UDP，但互相连不通。');
}
// And all that was found, as pairs.
export function rows(r) {
  const yes = text('yes', '可以'), no = text('no', '不行');
  return [
    [text('Server: UDP out', '服务器能向外发 UDP'), r.udp ? yes : no],
    [text('Server: same port for everybody', '服务器的公网端口固定'), r.steady == null ? '–' : r.steady ? text('yes (easy to reach)', '是（容易直连）') : text('no (hard to reach)', '否（难直连）')],
    [text('Server: IPv6', '服务器有 IPv6'), r.six ? text('yes', '有') : text('no', '没有')],
    [text('This device: UDP out', '这台设备能向外发 UDP'), r.phone ? yes : no],
    [text('This device: same port for everybody', '这台设备的公网端口固定'), r.phone_steady == null ? text('not known', '无法判断') : r.phone_steady ? text('yes (easy to reach)', '是（容易直连）') : text('no (hard to reach)', '否（难直连）')],
    [text('This device: IPv6', '这台设备有 IPv6'), r.phone_six ? text('yes', '有') : text('no', '没有')],
    [text('Relay', '中转'), {off: text('not set up', '没有设置'), yes: text('ready', '可用'), no: text('set up, but it does not work: see the log', '已设置，但不可用，原因见日志'), full: text("this month's amount is used up", '本月用量已满')}[r.relay] ?? '–'],
    ...(r.relay && r.relay !== 'off' ? [[text('Relayed this month', '本月中转用量'), `${(r.relayed / 1e9).toFixed(2)} GB`]] : []),
    [text('UDP: round trip, median / slowest 5 %', 'UDP 来回延迟，中位 / 最慢 5%'), r.way ? `${ms(r.way.median)} / ${ms(r.way.slow)}` : '–'],
    [text('UDP: lost', 'UDP 丢包'), r.way ? `${((1 - r.way.came / r.way.sent) * 100).toFixed(1)} %` : '–'],
    [text('Now (TCP): round trip, median / slowest 5 %', '现在的线路（TCP）来回延迟，中位 / 最慢 5%'), `${ms(r.tcp.median)} / ${ms(r.tcp.slow)}`],
  ];
}
