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
  const list = [text('All programs', '程序列表'), () => { location.href = '/apps'; }];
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
    const show = () => open(`/app/${window}`, '_blank');
    if (!show()) tell(text(`“${title}” has opened.`, `“${title}”已打开。`), [[text('Show it in a new tab', '在新标签页中显示'), show], [text('Later', '稍后'), () => {}]]);
  }

  function back() {
    if (!put_away || document.hidden) return;
    put_away = false;
    note.hidden = true;
    to.send('f');
  }

  return {
    address: `${location.pathname}/session`,
    get over() { return over; },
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
        history.replaceState(null, '', `/app/${rest}`);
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
