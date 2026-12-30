// What the page shows before the server has done it: a window goes with the pointer, or comes to the front, when the mouse says so
// and not a round trip later. For that the page keeps the pictures of the windows as it has seen them, in memory only, and is told
// where they are (gateway.py: "W"). It is a guess. The server's picture takes its place as soon as that is there, whatever it is.
'use strict';

const ahead = (() => {
  const kMoves = 4;         // pixels until a press is a drag, as for the kernel (sizing.cpp)
  const kPatience = 1200;   // ms after the server has heard of it, and longer than that took: then it does something else
  const kDragged = 2500;    // the same for a window that was dragged: rarely wrong, and it would jump back
  const kLongest = 20000;   // ms without any answer
  const kKept = 16;         // windows whose pictures are kept, and how many pixels these may have together
  const kKeptPixels = 25e6;
  const front = document.getElementById('ahead'), under = document.getElementById('under');

  let windows = [], lowest = 0;  // from the front to the back
  let buttons = [];              // on the taskbar: each window's number, and where
  const pictures = new Map();    // by the window's number; 0 for what is behind all of them
  let press = null;              // where the button went down, on a window that can be dragged
  let pressed = null;            // the same on the taskbar
  let guess = null;              // what is shown now

  // The parts of rectangles (left, top, right, bottom) that are not in another one.
  const without = (all, [l, t, r, b]) => all.flatMap(one => {
    const [x, y, right, bottom] = one, x1 = Math.max(x, l), y1 = Math.max(y, t), x2 = Math.min(right, r), y2 = Math.min(bottom, b);
    if (x1 >= x2 || y1 >= y2) return [one];
    return [[x, y, right, y1], [x, y1, x1, y2], [x2, y1, right, y2], [x, y2, right, bottom]].filter(([l, t, r, b]) => l < r && t < b);
  });
  const wider = ([l, t, r, b], n) => [l - n, t - n, r + n, b + n];
  const has = ([l, t, r, b], x, y) => x >= l && x < r && y >= t && y < b;

  function sheet(width, height) {
    const canvas = document.createElement('canvas');
    canvas.width = width;
    canvas.height = height;
    return canvas;
  }
  // On the page, in the desktop's coordinates.
  function put(canvas, x, y) {
    Object.assign(canvas.style, {left: x / scale + 'px', top: y / scale + 'px', width: canvas.width / scale + 'px', height: canvas.height / scale + 'px'});
    return canvas;
  }

  // The same with what its GPU pictures show, for when it is not on the desktop any more: right before they go.
  function compose({id, rect: [l, t, r, b]}) {
    const kept = pictures.get(id);
    if (!kept) return;
    const whole = sheet(r - l, b - t), paint = whole.getContext('2d');
    let any = false;
    for (const {canvas: picture, place, clip: [x, y, right, bottom], left, top, kx, ky} of [...layers.values()].sort((a, b) => a.canvas.style.zIndex - b.canvas.style.zIndex)) {
      if (place !== behind || x < l || y < t || right > r || bottom > b || !picture.width || !picture.height) continue;
      any = true;
      paint.save();
      paint.beginPath();
      paint.rect(x - l, y - t, right - x, bottom - y);
      paint.clip();
      paint.drawImage(picture, left - l, top - t, picture.width * kx, picture.height * ky);
      paint.restore();
    }
    if (!any) return;
    paint.drawImage(kept.picture, 0, 0);
    Object.assign(kept, {whole, composed: performance.now()});
  }

  // Whether all of a window has been seen: looked at in few points, which is enough for what was behind another window.
  const glance = new OffscreenCanvas(24, 24).getContext('2d', {willReadFrequently: true});
  function whole({mask}) {
    glance.clearRect(0, 0, 24, 24);
    glance.drawImage(mask, 0, 0, 24, 24);
    const {data} = glance.getImageData(0, 0, 24, 24);
    for (let i = 3; i < data.length; i += 4) if (data[i] < 250) return false;
    return true;
  }
  // What a window looks like, for the taskbar; nothing when not all of it has been seen.
  function picture(id) {
    remember();
    const window = windows.find(w => w.id === id), kept = pictures.get(id);
    if (window?.layers && kept) compose(window);
    return kept && (kept.whole ?? (whole(kept) ? kept.picture : undefined));
  }

  function plan([down, count, ...numbers]) {
    lowest = down;
    const before = shown ? [] : windows;
    windows = [];
    buttons = Array.from({length: count}, (_, i) => ({id: numbers[i * 5], rect: numbers.slice(i * 5 + 1, i * 5 + 5)}));
    for (let i = count * 5; i + 9 <= numbers.length;) {
      const [id, l, t, r, b, shadow, kind, layers, grabs] = numbers.slice(i, i += 9);
      const window = {id, rect: [l, t, r, b], shadow, mixed: (kind & 1) !== 0, dead: (kind & 2) !== 0, top: (kind & 4) !== 0, own: (kind & 8) !== 0, layers, grabs: []};
      for (let n = 0; n < grabs; ++n, i += 4) {
        const [x, y, right, bottom] = numbers.slice(i, i + 4);
        window.grabs.push([l + x, t + y, l + right, t + bottom]);
      }
      windows.push(window);
    }
    // A program may take its pictures away before its window goes.
    for (const w of before) if (w.layers && !w.mixed && !windows.find(n => n.id === w.id)?.layers) compose(w);
    check();
  }

  // Keeps what is seen of each window, before that changes. mask: which parts have ever been seen.
  function remember() {
    if (shown || !canvas.width || !windows.length) return;
    const covered = [], all = [0, 0, canvas.width, canvas.height];
    for (const {id, rect, shadow, mixed, layers: gpu} of [...windows, {id: 0, rect: all, shadow: 0}]) {
      if (!mixed) {
        const [l, t, r, b] = rect, width = r - l, height = b - t;
        let kept = pictures.get(id);
        if (!kept || kept.picture.width !== width || kept.picture.height !== height) kept = {picture: sheet(width, height), mask: sheet(width, height)};
        pictures.delete(id);
        pictures.set(id, kept);  // the last one used is the last one in the map
        const seen = covered.reduce(without, [[Math.max(l, 0), Math.max(t, 0), Math.min(r, all[2]), Math.min(b, all[3])]].filter(([l, t, r, b]) => l < r && t < b));
        const picture = kept.picture.getContext('2d'), mask = kept.mask.getContext('2d');
        for (const [x, y, right, bottom] of seen) {
          const place = [x - l, y - t, right - x, bottom - y];
          picture.clearRect(...place);
          picture.drawImage(canvas, x, y, right - x, bottom - y, ...place);
          mask.fillRect(...place);
        }
        Object.assign(kept, {rect, shadow});
        if (!gpu && performance.now() - kept.composed > 3000) kept.whole = null;  // it does without the GPU now
      }
      covered.push(wider(rect, shadow));
    }
    let all_pixels = 0;
    for (const {picture} of pictures.values()) all_pixels += picture.width * picture.height;
    for (const [id, {picture}] of pictures) {
      if (pictures.size <= kKept && all_pixels <= kKeptPixels) break;
      if (id && !windows.some(w => w.id === id)) pictures.delete(id), all_pixels -= picture.width * picture.height;  // the one that was seen the longest time ago
    }
  }

  // What is behind a window, as far as it has ever been seen; where a program draws with the GPU it is left open for that.
  function behind_it(window) {
    const [l, t, r, b] = wider(window.rect, window.shadow), patch = sheet(r - l, b - t), paint = patch.getContext('2d');
    paint.imageSmoothingQuality = 'low';
    paint.drawImage(canvas, 0, 0, 1, 1);  // one colour for what nobody knows
    paint.drawImage(pictures.get(0)?.picture ?? canvas, 0, 0, 1, 1);
    const [red, green, blue] = paint.getImageData(0, 0, 1, 1).data;
    paint.fillStyle = `rgb(${red} ${green} ${blue})`;
    paint.fillRect(0, 0, patch.width, patch.height);
    for (const {id, rect: [x, y]} of [{id: 0, rect: [0, 0]}, ...windows.toReversed()]) {
      const kept = id !== window.id && pictures.get(id);
      if (!kept) continue;
      paint.globalCompositeOperation = 'destination-out';
      paint.drawImage(kept.mask, x - l, y - t);
      paint.globalCompositeOperation = 'source-over';
      paint.drawImage(kept.picture, x - l, y - t);
    }
    return put(patch, l, t);
  }

  function begin(window) {
    stop();
    remember();
    const kept = pictures.get(window.id);
    if (!kept) return;
    const box = document.createElement('div'), layers = document.createElement('div'), picture = sheet(kept.picture.width, kept.picture.height);
    const there = windows.includes(window);
    picture.getContext('2d').drawImage(there ? kept.picture : kept.whole ?? kept.picture, 0, 0);
    const [l, t] = window.rect;
    if (window.shadow) picture.style.boxShadow = `0 ${window.shadow / 4 / scale}px ${window.shadow / scale}px rgb(0 0 0 / .4)`;
    box.append(layers, put(picture, l, t));
    guess = {window, there, gpu: !there && !!kept.whole, layers, box, x: 0, y: 0, asked: 0, heard: 0, sure: false, let_go: 0, order: true};
    // What is always in front stays there.
    let top = [];
    for (const w of windows) if (w.top && w.id !== window.id) top = [...without(top, w.rect), w.rect];
    const path = top.map(all => all.map(n => n / scale)).map(([l, t, r, b]) => `M${l} ${t}H${r}V${b}H${l}Z`).join('');
    front.style.clipPath = path && !window.top ? `path("M-9999 -9999V99999H99999V-9999Z${path}")` : '';
    // The desktop's picture is the server's business. It only is not shown where the window was.
    if (there) {
      const patch = behind_it(window), hole = patch.style;
      under.replaceChildren(patch);
      canvas.style.mask = `linear-gradient(#000 0 0) ${hole.left} ${hole.top} / ${hole.width} ${hole.height} no-repeat exclude, linear-gradient(#000 0 0)`;
    }
    front.replaceChildren(box);
    arrange();
    guess.timer = setInterval(check, 100);
    ask_for(guess);
  }
  // The answer comes behind all that waits on the line: only from then on it counts how long the server takes.
  function ask_for(what) {
    what.asked = performance.now();
    what.heard = 0;
    setTimeout(() => send(`e ${Math.ceil(performance.now())}`));  // after what the mouse did
  }
  // It was chosen on a taskbar.
  function bring(id) {
    if (guess || shown) return;
    const window = windows.find(w => w.id === id), kept = pictures.get(id);
    if (window ? !window.mixed && window !== windows.find(w => !w.mixed && !w.top) : kept) begin(window ?? {id, ...kept, layers: 0});
    if (guess) guess.let_go = performance.now(), ask_for(guess);
  }
  function end() {
    if (!guess) return;
    clearInterval(guess.timer);
    guess = null;
    canvas.style.mask = '';
    arrange();  // takes the layers back
    front.replaceChildren();
    under.replaceChildren();
  }

  // Whether the server has done what is shown, or something else.
  function check() {
    if (!guess) return;
    const {window, x, y, sure, let_go, asked, heard} = guess, now = windows.find(w => w.id === window.id);
    if (!now && guess.there) return end();
    const late = heard ? performance.now() - heard - (heard - asked) : 0, patience = guess.dragged ? kDragged : kPatience;
    if ((late > (sure ? 4 * patience : patience) || performance.now() - asked > kLongest) && (!sure || let_go)) return end();
    if (!now) return;
    const moved = now.rect.some((n, i) => n !== window.rect[i]), wanted = [x, y, x, y].every((n, i) => Math.abs(now.rect[i] - window.rect[i] - n) < 3);
    const first = windows.find(w => !w.mixed && (!w.top || window.top)) === now;
    // A program that comes back has to draw first.
    if (guess.dragged ? moved && (wanted || !let_go) : first && (now.layers || !guess.gpu)) end();
  }

  function pointer(event, x, y) {
    if (event.type === 'pointerdown') {
      press = null;
      pressed = event.button ? null : buttons.find(b => has(b.rect, x, y));
      if (event.button || shown || guess) return;
      const window = windows.find(w => has(w.rect, x, y));
      if (!window || window.mixed || window.dead) return;
      const above = windows.slice(0, windows.indexOf(window)).some(w => !w.top && !w.mixed && without([window.rect], w.rect)[0] !== window.rect);
      if (above) begin(window);
      if (window.grabs.some(g => has(g, x, y))) press = {window, x, y};
    } else if (event.type === 'pointerup') {
      if (guess) guess.let_go = performance.now(), ask_for(guess);
      press = null;
      if (pressed && has(pressed.rect, x, y) && !guess && !shown) {  // its window comes, unless it is in front: then it goes
        bring(pressed.id);
      }
      pressed = null;
    } else if (press && event.buttons & 1) {
      const dx = x - press.x, dy = y - press.y, {window} = press;
      if (!guess?.dragged && Math.abs(dx) < kMoves && Math.abs(dy) < kMoves) return;
      if (shown) return;  // the server has it now
      if (!guess && !press.over) begin(window);
      if (!guess) return;
      press.over = guess.dragged = true;
      guess.x = dx;
      guess.y = Math.min(lowest, Math.max(0, window.rect[1] + dy)) - window.rect[1];
      guess.box.style.transform = `translate(${guess.x / scale}px, ${guess.y / scale}px)`;
    }
  }

  // ---- the wheel ----
  const over_all = document.getElementById('scrolled');
  const panes = new Map();  // by the window's number, for the windows that are in the desktop's own picture
  let pane = null;          // the one that moves, its window and what shows it
  const away = () => globalThis.webntLine?.away ?? 500;

  // Whether it could be shown.
  function turn(by, x, y, how) {
    if (guess || shown) return false;
    const window = windows.find(w => has(w.rect, x, y));
    if (!window || window.mixed || window.dead) return false;
    if (how?.finger) how.own = window.own;
    if (window.layers) {  // the program's GPU pictures are the worker's to move
      const [name, layer] = [...layers].filter(([, l]) => l.place === behind && has(l.clip, x, y)).sort(([, a], [, b]) => b.canvas.style.zIndex - a.canvas.style.zIndex)[0] ?? [];
      if (layer) gpus.get(layer.gpu)?.postMessage({turn: how?.finger ? by / layer.ky : by, show: name, x: (x - layer.left) / layer.kx, y: (y - layer.top) / layer.ky, away: away(), how});
      return true;
    }
    const [l, t, r, b] = window.rect, size = `${r - l} ${b - t}`;
    let mine = panes.get(window.id);
    if (mine?.size !== size) panes.set(window.id, mine = Object.assign(new Panes(), {size}));
    const now = performance.now(), last = pane, next = mine.at(x - l, y - t);
    if (last?.pane !== next) stop(), pane = {pane: next, window: window.id, picture: sheet(1, 1)};
    next.turn(by, now, away(), how);
    pane.timer ??= requestAnimationFrame(roll);
    return true;
  }
  function stop() {
    if (pane?.timer) cancelAnimationFrame(pane.timer);
    if (pane) pane.pane.turns = [], pane.pane.shown = 0;
    pane = null;
    over_all.replaceChildren();
  }
  function roll() {
    pane.timer = null;
    show_moved();
    if (pane.pane.busy(performance.now())) pane.timer = requestAnimationFrame(roll);
  }
  // What a page has behind its text, going by a row of it. Nothing if it is a picture or a map: there what was seen before stays,
  // rather than one of its colours over all of it.
  const taste = Object.assign(document.createElement('canvas'), {width: 48, height: 1}).getContext('2d', {willReadFrequently: true});
  taste.imageSmoothingEnabled = false;
  function ground(x, y, width) {
    const now = performance.now(), known = pane.ground;
    if (known?.y === y && now - known.at < 150) return known.colour;
    taste.clearRect(0, 0, 48, 1);
    taste.drawImage(canvas, x, y, width, 1, 0, 0, 48, 1);
    const counts = new Map(), {data} = taste.getImageData(0, 0, 48, 1);
    for (let i = 0; i < data.length; i += 4) {
      const colour = `rgb(${data[i]} ${data[i + 1]} ${data[i + 2]} / ${data[i + 3] / 255})`;
      counts.set(colour, (counts.get(colour) ?? 0) + 1);
    }
    const [colour, most] = [...counts].reduce((a, b) => b[1] > a[1] ? b : a);
    pane.ground = {y, at: now, colour: most >= 24 ? colour : null};
    return pane.ground.colour;
  }
  // The pane, moved by what the server has not done yet, over what it has.
  function show_moved() {
    const by = pane.pane.step(performance.now()), window = windows.find(w => w.id === pane.window);
    if (!by || !window || !pane.pane.area) return over_all.replaceChildren();
    const {picture} = pane, [x, y] = window.rect, [l, t, r, b] = pane.pane.area, width = r - l, height = b - t;
    if (picture.width !== width || picture.height !== height) picture.width = width, picture.height = height;
    const paint = picture.getContext('2d');
    paint.clearRect(0, 0, width, height);
    const empty = ground(x + l, y + (by > 0 ? t : b - 1), width);
    if (empty) paint.fillStyle = empty, paint.fillRect(0, by > 0 ? 0 : height + by, width, Math.abs(by));
    paint.drawImage(canvas, x + l, y + t, width, height, 0, by, width, height);
    // Not over the windows in front of it.
    let seen = [[0, 0, width, height]];
    for (const w of windows.slice(0, windows.indexOf(window))) seen = without(seen, w.rect.map((n, i) => n - (i % 2 ? y + t : x + l)));
    picture.style.clipPath = `path("${seen.map(all => all.map(n => n / scale)).map(([l, t, r, b]) => `M${l} ${t}H${r}V${b}H${l}Z`).join('') || 'M0 0'}")`;
    put(picture, x + l, y + t);
    if (picture.parentNode !== over_all) over_all.replaceChildren(picture);
  }
  function moved(by, [l, t, r, b]) {
    const window = pane && windows.find(w => w.id === pane.window), now = performance.now();
    if (!window || !pane.pane.busy(now) || !by) return;
    const [x, y, right, bottom] = window.rect, area = [Math.max(l, x) - x, Math.max(t, y) - y, Math.min(r, right) - x, Math.min(b, bottom) - y];
    if (area[0] < area[2] && area[1] < area[3]) pane.pane.went_by(by, area, now);
  }
  function redrawn(parts) {
    const window = pane && windows.find(w => w.id === pane.window), area = pane?.pane.area;
    if (!window || !area) return;
    const [x, y] = window.rect;
    let much = 0;
    for (const [l, t, size] of parts) if (pane.pane.has(l - x + 1, t - y + 1)) much += size;
    if (much > (area[2] - area[0]) * (area[3] - area[1]) / 2) pane.pane.redrawn(performance.now());
  }

  // ---- a finger that scrolls ----
  // It does here what the kernel makes of it there (touch.cpp: finger_moved, touch_roll), from the same numbers.
  const kAsks = 300;                   // ms between questions to the server how far it is
  let asked = 0;
  function ask(now) {
    if (now - asked > kAsks) asked = now, send(`e ${Math.round(now)}`);
  }
  // Everything of it was sent before.
  function ask_after() {
    setTimeout(() => { asked = 0, ask(performance.now()); }, 20);
  }
  function answered(sent) {
    if (guess && !guess.heard && sent >= guess.asked) guess.heard = performance.now();
    pane?.pane.answered(sent, performance.now());
    for (const gpu of gpus.values()) gpu.postMessage({answered: performance.timeOrigin + sent});
  }
  const kHold = 500, kRest = 60;       // ms until it does something else; and that it has not moved for, when it does not throw
  const kSlows = 325;                  // ms in which what was thrown gets slower by a factor of e
  const kFastest = 0.2, kSlowest = 0.04;  // pixels a ms, for it to be thrown and to come to rest
  let swipe = null, thrown = null;
  // state: 1 it has come, 2 moved, 3 gone, 4 it does not count; alone: it is the only one
  function finger(state, x, y, at, alone) {
    if (state === 1) {
      rest();
      const window = windows.find(w => has(w.rect, x, y));
      if (alone && window && !press && !pressed) swipe = {x0: x, y0: y, y, at, began: at, speed: 0, own: window.own, scrolls: false};
      return;
    }
    if (!swipe) return;
    if (state === 2) {
      const dpi = Math.max(96, Math.min(480, Math.round(scale * 4) * 24)), slop = (swipe.own ? 15 : 10) * dpi / 96, {x0, y0} = swipe;
      if (!swipe.scrolls) {
        if (Math.hypot(x - x0, y - y0) <= slop) return;
        if (at - swipe.began >= kHold || Math.abs(x - x0) > Math.abs(y - y0)) return void (swipe = null);
        swipe.scrolls = true;
        if (swipe.own) swipe.y += Math.sign(y - y0) * Math.min(slop, Math.abs(y - y0));  // browsers begin from there
      }
      const by = y - swipe.y, ms = Math.max(at - swipe.at, 1);
      if (by && !turn(by, x0, y0, {finger: true})) return void (swipe = null);
      ask(performance.now());
      swipe.speed += (by / ms - swipe.speed) * Math.min(1, ms / 30);
      swipe.y = y, swipe.at = at;
      return;
    }
    const {scrolls, speed, x0, y0} = swipe;
    if (scrolls) ask_after();
    if (state === 3 && scrolls && at - swipe.at < kRest && Math.abs(speed) > kFastest) {
      thrown = {speed, x: x0, y: y0, at: performance.now()};
      thrown.timer = requestAnimationFrame(roll_on);
    }
    swipe = null;
  }
  function roll_on() {
    const now = performance.now(), ms = Math.min(now - thrown.at, 100), {speed, x, y} = thrown;
    if (!turn(speed * ms, x, y, {finger: true, thrown: true})) return void (thrown = null);
    thrown.at = now;
    ask(now);
    thrown.speed *= Math.exp(-ms / kSlows);
    if (Math.abs(thrown.speed) > kSlowest) thrown.timer = requestAnimationFrame(roll_on);
    else thrown = null, ask_after();
  }
  // Nothing goes on by itself.
  function rest() {
    if (thrown) cancelAnimationFrame(thrown.timer);
    if (thrown || swipe?.scrolls) ask_after();
    swipe = thrown = null;
  }

  // Where the picture with this number in "b" goes, if it is in the window that is shown: the windows' are there from the back to the front.
  function holder(number) {
    if (!guess) return null;
    let first = 0;
    for (const w of windows.toReversed()) {
      if (w.id === guess.window.id) return number >= first && number < first + w.layers ? guess.layers : null;
      first += w.layers;
    }
    return null;
  }

  return {get windows() { return windows; }, get buttons() { return buttons; }, plan, remember, picture, bring, pointer, holder, end, turn, finger, rest, answered, moved, redrawn,
          drawn: () => { if (pane) show_moved(); },
          confirmed: () => { if (guess) guess.sure = true; },
          arrived: () => { stop(), end(); },
          forget: () => { rest(), stop(), end(), pictures.clear(), panes.clear(); }};  // the desktop has another scale
})();
