// One program in a tab of its own: what the desktop's page (desktop.js) does otherwise then. apps.py has what goes over the wire.
'use strict';

const app = !location.pathname.startsWith('/app/') ? null : (() => {
  const note = document.createElement('div');
  note.id = 'note';
  note.setAttribute('role', 'status');
  note.hidden = true;
  document.body.append(note);
  let to = null, over = false, put_away = false;
  const seen = () => { if (to) to.send(`H ${document.hidden ? 0 : 1}`); };

  // Buttons: what they are called and what they do. Whole: the note is about all of the tab.
  function tell(what, buttons = [], whole = false) {
    note.className = whole ? 'whole' : '';
    note.replaceChildren(what, ...buttons.map(([name, act]) => {
      const button = document.createElement('button');
      button.textContent = name;
      button.onclick = () => {
        note.hidden = true;
        act();
        document.getElementById('keys').focus({preventScroll: true});
      };
      return button;
    }));
    note.hidden = false;
  }
  const list = [text('All programs', '程序列表'), () => { location.href = `/apps${location.search}`; }];
  function end(what, ...buttons) {
    over = true;
    document.getElementById('say').textContent = '';
    tell(what, [...buttons, list], true);
  }

  function icon(address) {
    let link = document.querySelector('link[rel=icon]');
    if (!link) {
      link = document.createElement('link');
      link.rel = 'icon';
      document.head.append(link);
    }
    link.href = address;
  }

  // The browser lets us open a tab by ourselves only right after the user has done something here, or where they allow it for this address.
  function another(window, title) {
    const show = () => open(`/app/${window}${location.search}`, '_blank');
    if (!show()) tell(text(`“${title}” has opened.`, `“${title}”已打开。`), [[text('Show it in a new tab', '在新标签页中显示'), show], [text('Later', '稍后'), () => {}]]);
  }

  // ---- what another tab draws ----
  // All that a program draws with the GPU is in the tab whose worker (gpu.js) does it, also when windows of it are in other tabs.
  // Browsers hand a canvas or a picture of the GPU to another page badly or not at all, so its pixels come: those that are new.
  let me = '', channel = null;
  const drawers = new Map();  // by number: {shown: by name {message, canvas, paint}, postMessage}
  function elsewhere(gpu) {
    if (!channel) {
      me = `${Date.now()} ${Math.random()}`;
      channel = new BroadcastChannel('dockernt-gpu');
      const ask = (gpu, one) => {
        one.waits = true;
        channel.postMessage({...one.message, gpu, tab: me, rests: document.hidden});
      };
      const ask_all = test => { for (const [gpu, {shown}] of drawers) for (const one of shown.values()) if (test(gpu, one)) ask(gpu, one); };
      channel.onmessage = ({data}) => { if (data.begun) ask_all(gpu => gpu === data.begun); };  // it has not heard what was said before
      setInterval(() => { if (!document.hidden) ask_all((gpu, one) => one.waits); }, 1000);  // messages get lost (gpu.js)
      new BroadcastChannel(`dockernt-gpu ${me}`).onmessage = ({data}) => {
        const {gpu, show, surface, width, height, x, y, w, h, stride, pixels} = data, one = drawers.get(gpu)?.shown.get(show);
        if (one) {
          const {canvas, paint} = one;
          if (surface === one.message.surface) one.waits = false;
          if (canvas.width !== width || canvas.height !== height) canvas.width = width, canvas.height = height;
          paint.putImageData(new ImageData(new Uint8ClampedArray(pixels), stride, h), x, y, 0, 0, w, h);
          to.counted(gpu);
          if (!helped) helped = true, to.say_who_draws();
        }
        channel.postMessage({gpu, tab: me, seen: show});
      };
      addEventListener('pagehide', () => channel.postMessage({tab: me, bye: true}));
      addEventListener('pageshow', ({persisted}) => { if (persisted) location.reload(); });
      document.addEventListener('visibilitychange', () => document.hidden ? channel.postMessage({tab: me, rests: true}) : ask_all(() => true));
    }
    let drawer = drawers.get(gpu);
    if (!drawer) drawers.set(gpu, drawer = {shown: new Map(), postMessage({canvas, ...message}) {
      const {show, hide, turn} = message;
      if (turn) return;  // the wheel: that goes before the program only where the picture is
      if (hide) this.shown.delete(hide);
      else if (canvas) this.shown.set(show, {message, canvas, paint: canvas.getContext('2d'), waits: true});
      else if (show) Object.assign(this.shown.get(show), {message, waits: true});
      channel.postMessage({...message, gpu, tab: me, rests: document.hidden});
    }});
    return drawer;
  }
  let helped = false;

  function back() {
    if (!put_away || document.hidden) return;
    put_away = false;
    note.hidden = true;
    to.send('f');
  }

  return {
    address: `${location.pathname}/session`,
    get over() { return over; },
    get helped() { return helped; },
    elsewhere,
    // Browsers stop pages that nobody has seen for a while, but not while they hold a lock. Other tabs may need what this one draws.
    stay_awake(worker) {
      navigator.locks?.request(`dockernt-gpu ${Math.random()}`, {mode: 'shared'}, () => new Promise(done => {
        worker.addEventListener('message', ({data}) => { if (data === 'ended') done(); });
      })).catch(() => {});
    },
    start(with_) {
      to = with_;
      document.addEventListener('visibilitychange', () => { seen(); back(); });
      addEventListener('focus', () => { if (!put_away) to.send('f'); });
    },
    sized(width, height) {  // the kernel shows the window alone from now on, so it can have the keyboard
      if (document.hasFocus() && !put_away) to.send('f');
      // A window that cannot be made smaller may be larger than the tab.
      document.body.style.overflow = width > innerWidth + 2 || height > innerHeight + 2 ? 'auto' : '';
    },
    taken() {
      end(text('This program is shown in another tab, or the desktop is open.', '这个程序已在别的标签页中显示，或者已切换到桌面模式。'),
          [text('Show it here', '在这里显示'), () => location.reload()]);
      return '';
    },
    told(line) {
      const rest = line.slice(2);
      switch (line[0]) {
      case 'A':  // reloading the page is not to start it once more
        history.replaceState(null, '', `/app/${rest}${location.search}`);
        note.hidden = true;
        seen();
        to.wishes();  // what was said before there was a window is lost
        to.listen();
        break;
      case 'T':
        document.title = rest || 'dockerNT';
        break;
      case 'I':
        icon(rest);
        break;
      case 'Y': {  // the program, of which the browser can make an app
        const link = document.querySelector('link[rel=manifest]') ?? document.createElement('link');
        link.rel = 'manifest';
        link.crossOrigin = 'use-credentials';
        link.href = `/app/${rest}.webmanifest`;
        document.head.append(link);
        break;
      }
      case 'N': {
        const [, window, title] = /^(\d+) ?(.*)$/.exec(rest);
        another(window, title);
        break;
      }
      case 'P':
        tell(text('No window has come yet. The program may be slow to start, or it is open already.', '窗口还没有出现。程序可能启动较慢，也可能已经打开了。'), [list], true);
        break;
      case 'm':
        put_away = true;
        tell(text('The window is minimized.', '窗口已最小化。'), [[text('Restore', '还原'), back]], true);
        break;
      case 'U':
        end(text('There is no such program.', '没有这个程序。'));
        break;
      case 'E':
        end(text('The program has closed.', '程序已关闭。'));
        close();  // only a tab that a page has opened
        break;
      }
    },
  };
})();
