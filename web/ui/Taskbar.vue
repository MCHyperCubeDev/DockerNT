<script>
const text = window.webntText, shell = window.webntShell;
// What shell/taskbar.cpp does: command().
export const kDo = {bring: 2, minimize: 3, desktop: 4, explorer: 5, tasks: 6, run: 7, off: 8, restart: 9, start: 10, pin: 11, unpin: 12, left: 13, right: 14, notes: 15, view: 16};
export const act = (what, number = 0) => shell.send(`U ${kDo[what]} ${number}`);
</script>

<script setup>
// The taskbar, as in Windows 11 (its measures: tests/win11), over the bottom of the desktop. Windows leaves that place free (shell/taskbar.cpp: place), and
// tells what there is to show: web/desktop/bar.py.
import {computed, h, nextTick, reactive, ref, shallowReactive} from 'vue';
import {Border, Button, Flyout, FontIcon, MenuFlyout, ToolTipService} from 'winuionweb';
import Preview, {ask} from './Preview.vue';
import Start from './Start.vue';

const now = shallowReactive({windows: shell.windows, programs: shell.programs, pins: shell.pins, tray: shell.tray, unread: shell.unread, front: shell.front, icons: new Map(shell.icons)});
const keys = document.getElementById('keys');
const covered = ref(shell.covered()), start = ref(), above = ref(), started = ref(false);
addEventListener('webnt-shell', ({detail}) => {
  for (const name of ['windows', 'programs', 'pins', 'tray', 'unread', 'front']) if (name in detail) now[name] = shell[name];
  if (detail.icon || detail.windows) now.icons = new Map(shell.icons);
  if (detail.plan || detail.windows) covered.value = shell.covered();
  if (detail.menu) start.value.toggle();
});

// ---- a button for each program ----
// What is pinned has one always. By the program's file; the browser remembers it.
const pinned = ref(['explorer.exe', 'msedge.exe']);
try { pinned.value = JSON.parse(localStorage.getItem('dockernt-taskbar')) ?? pinned.value; } catch { /* there is no storage */ }
function pin(program, on) {
  pinned.value = [...pinned.value.filter(p => p !== program), ...on ? [program] : []];
  try { localStorage.setItem('dockernt-taskbar', JSON.stringify(pinned.value)); } catch { /* there is no storage */ }
}
const start_of = program => now.programs?.find(p => p.target === program) ?? (program === 'explorer.exe' ? now.programs?.find(p => /^(File Explorer|文件资源管理器)$/.test(p.name)) : undefined);
const groups = computed(() => {
  const all = new Map();
  for (const program of pinned.value) if (start_of(program)) all.set(program, {program, windows: []});
  for (const [id, title, program, minimized] of now.windows) {
    if (!all.has(program)) all.set(program, {program, windows: []});
    all.get(program).windows.push({id, title, minimized: !!minimized, icon: now.icons.get(id) ?? start_of(program)?.icon});
  }
  return [...all.values()];
});
const front = group => group.windows.some(w => w.id === now.front && !w.minimized);
const icon_of = group => (group.windows.find(w => w.id === now.front) ?? group.windows[0] ?? start_of(group.program)).icon;
const name_of = group => start_of(group.program)?.name ?? group.windows[0]?.title ?? group.program;
const open = group => { const program = start_of(group.program); if (program) act('start', program.id); };

const previews = ref(), shown = ref(''), places = reactive({});
const seen = computed(() => groups.value.find(g => g.program === shown.value));
let timer = 0;
const later = (what, wait) => { clearTimeout(timer); timer = setTimeout(what, wait); };
async function preview(group) {
  clearTimeout(timer);
  if (start.value.open() || !group.windows.length) return;
  shown.value = group.program;
  await nextTick();
  previews.value.ShowAt(places[group.program].querySelector('.over'), {Placement: 'Top', ShowMode: 'Transient'});
}
function hide() {
  clearTimeout(timer);
  previews.value?.Hide(false);
}
const enter = (event, group) => { if (event.pointerType === 'mouse') later(() => preview(group), previews.value.IsOpen ? 80 : 400); };
const leave = event => { if (event.pointerType === 'mouse') later(hide, 250); };
function desktop() {
  for (const [id, , , minimized] of now.windows) if (!minimized) ask(id);
  act('desktop');
}
function bring(w) {
  shell.bring(w.id);
  act('bring', w.id);
}
function press(group) {
  if (!group.windows.length) return open(group);
  if (group.windows.length > 1) return previews.value.IsOpen && shown.value === group.program ? hide() : preview(group);
  hide();
  const [w] = group.windows;
  if (w.id === now.front && !w.minimized) ask(w.id), act('minimize', w.id);
  else bring(w);
}
function choose(w) {
  hide();
  bring(w);
}
const shut = w => shell.send(`x ${w.id}`);

// ---- menus ----
const menu = ref(), items = ref([]);
const spot = ref();
function point(event) {  // over the empty part there is no button that the menu could go with
  spot.value.style.left = `${event.clientX}px`;
  return spot.value;
}
async function open_menu(event, what) {
  const button = event.currentTarget.querySelector(':scope > .over');
  hide();
  const place = button ?? point(event);
  items.value = what;
  await nextTick();
  menu.value.ShowAt(place, {Placement: button ? 'Top' : 'TopEdgeAlignedLeft'});
}
const of_group = (event, group) => open_menu(event, [
  ...start_of(group.program) ? [[name_of(group), h('img', {src: start_of(group.program).icon, width: 20, height: 20}), () => open(group)]] : [],
  ...!start_of(group.program) ? [] : pinned.value.includes(group.program) ? [[text('Unpin from taskbar', '从任务栏取消固定'), {Glyph: '\uE77A'}, () => pin(group.program, false)]]
    : [[text('Pin to taskbar', '固定到任务栏'), {Glyph: '\uE718'}, () => pin(group.program, true)]],
  ...group.windows.length ? [[group.windows.length > 1 ? text('Close all windows', '关闭所有窗口') : text('Close window', '关闭窗口'), {Glyph: '\uE8BB'}, () => group.windows.forEach(shut)]] : []]);
// Windows' own sign of Task Manager, which the library's font has not.
const kTasks = () => h('svg', {width: 20, height: 20, viewBox: '0 0 16 16', fill: 'none', stroke: 'currentColor', 'stroke-linejoin': 'round', 'stroke-linecap': 'round'}, [
  h('rect', {x: 1, y: 2.8, width: 14, height: 10.4, rx: 1.2}), h('path', {d: 'M1.5 9.4 2.9 10.4 4.9 4.9 6 7.8 7.5 9.9 8.7 10.3 10.7 4.9 11.9 8.9 13 8 14.7 8.3'})]);
const of_bar = event => open_menu(event, [[text('Task Manager', '任务管理器'), kTasks(), () => act('tasks')]]);
const of_start = event => open_menu(event, [
  [text('Task Manager', '任务管理器'), undefined, () => act('tasks')],
  [text('File Explorer', '文件资源管理器'), undefined, () => act('explorer')],
  [text('Run', '运行'), undefined, () => act('run')],
  null,
  [text('Shut down', '关机'), undefined, () => act('off')],
  [text('Restart', '重启'), undefined, () => act('restart')],
  null,
  [text('Desktop', '桌面'), undefined, desktop]]);

// A finger that stays is the right button. Some browsers say so themselves, Safari does not.
let held = null, came = false;  // came: the menu has, since something was pressed last
const let_go = () => { clearTimeout(held?.timer); held = null; };
addEventListener('pointerdown', event => {
  let_go();
  came = false;
  const at = event.target;
  if (event.pointerType !== 'touch' || !at.closest?.('#taskbar, #start-menu')) return;
  const {clientX, clientY} = event;
  held = {x: clientX, y: clientY, timer: setTimeout(() => {
    let_go();
    at.dispatchEvent(new MouseEvent('contextmenu', {bubbles: true, cancelable: true, clientX, clientY, button: 2}));
  }, 500)};
}, true);
addEventListener('pointermove', event => { if (held && Math.hypot(event.clientX - held.x, event.clientY - held.y) > 10) let_go(); }, true);
for (const type of ['pointerup', 'pointercancel', 'scroll']) addEventListener(type, let_go, true);
addEventListener('contextmenu', event => {
  if (!event.target.closest?.('#taskbar, #start-menu')) return;
  let_go();
  if (came) event.preventDefault(), event.stopPropagation();  // the browser's own after ours
  came = true;
}, true);
addEventListener('click', event => {  // the finger goes up: that is no click on what is under it
  if (came && event.pointerType === 'touch') event.preventDefault(), event.stopPropagation();
}, true);

// ---- the notification area ----
// The program's own menu comes where the icon is.
function tray(event, index, side) {
  const {left, width, top} = event.currentTarget.getBoundingClientRect(), k = shell.scale();
  const x = Math.round((left + width / 2) * k), y = Math.round(top * k);
  act(side, BigInt(index) << 32n | BigInt(y & 0xffff) << 16n | BigInt(x & 0xffff));
}
const told_of = computed(() => now.unread ? text(`${now.unread} new notifications`, `${now.unread} 个新通知`) : text('No new notifications', '没有新通知'));
const time = ref(''), date = ref(''), full = ref('');
function tick() {
  const at = new Date();
  time.value = at.toLocaleTimeString([], {hour: 'numeric', minute: '2-digit'});
  date.value = at.toLocaleDateString();
  full.value = at.toLocaleDateString([], {dateStyle: 'full'});
  setTimeout(tick, 60000 - at % 60000);
}
tick();
</script>

<template>
  <!-- It never takes the focus from what the keyboard types into. -->
  <div v-show="!covered" id="taskbar" role="toolbar" :aria-label="text('Taskbar', '任务栏')" @mousedown.prevent @contextmenu.prevent="of_bar">
    <s ref="spot" class="spot" />
    <div ref="above" class="above" />
    <Border Background="{ThemeResource AcrylicBackgroundFillColorBaseBrush}" Height="48">
      <div class="row">
        <div class="programs">
          <div class="item" :class="{started}" @contextmenu.prevent.stop="of_start">
            <s class="over" />
            <Button id="start" Style="SubtleButtonStyle" Width="40" Height="40" Padding="0" :ToolTipService.ToolTip="text('Start', '开始')" :aria-label="text('Start', '开始')" @Click="hide(), start.toggle()">
              <svg class="logo" viewBox="0 0 24 24" aria-hidden="true">
                <linearGradient id="logo" gradientUnits="userSpaceOnUse" x1="1" y1="1" x2="23" y2="23"><stop stop-color="#75f1ff" /><stop offset="1" stop-color="#1ba8ff" /></linearGradient>
                <path fill="url(#logo)" d="M.5 1h11v11H.5zM12.5 1h11v11h-11zM.5 13h11v11H.5zM12.5 13h11v11h-11z" />
              </svg>
            </Button>
          </div>
          <button id="search" type="button" @click="hide(), start.toggle()"><FontIcon :Glyph="'\uE721'" FontSize="16" /><span>{{ text('Search', '搜索') }}</span></button>
          <div class="item">
            <Button id="view" Style="SubtleButtonStyle" Width="40" Height="40" Padding="0" :ToolTipService.ToolTip="text('Task view', '任务视图')" :aria-label="text('Task view', '任务视图')" @Click="hide(), act('view')">
              <svg class="logo" viewBox="0 0 24 24" aria-hidden="true"><path fill="#ffffff52" d="M0 7h6v10h12v6H0z" /><path fill="#f4f4f4" d="M6 1h18v16h-6V7H6z" /><path fill="#c3c3c3" d="M6 7h12v10H6z" /></svg>
            </Button>
          </div>
          <div v-for="g in groups" :key="g.program" :ref="el => { places[g.program] = el; }" class="item program" :class="{front: front(g), many: g.windows.length > 1}"
               @pointerenter="enter($event, g)" @pointerleave="leave" @contextmenu.prevent.stop="of_group($event, g)">
            <s class="over" /><u /><u v-if="g.windows.length > 1" />
            <Button Style="SubtleButtonStyle" Width="40" Height="40" Padding="0" :aria-label="g.windows.map(w => w.title).join(', ') || name_of(g)" v-bind="g.windows.length ? {} : {'ToolTipService.ToolTip': name_of(g)}" @Click="press(g)">
              <img v-if="icon_of(g)" :src="icon_of(g)" alt=""><FontIcon v-else :Glyph="'\uECAA'" FontSize="20" />
            </Button>
            <i v-if="g.windows.length" />
          </div>
        </div>
        <div class="corner">
          <button v-for="([tip, icon], i) in now.tray" :key="i" type="button" class="tray" :ToolTipService.ToolTip="tip" :aria-label="tip" @click="tray($event, i, 'left')" @contextmenu.prevent.stop="tray($event, i, 'right')">
            <img v-if="icon" :src="icon" alt="">
          </button>
          <button id="clock" type="button" :ToolTipService.ToolTip="full" @click="act('notes')">{{ time }}<br>{{ date }}</button>
          <button id="notes" type="button" :class="{unread: now.unread}" :ToolTipService.ToolTip="told_of" :aria-label="told_of" @click="act('notes')"><FontIcon :Glyph="'\uEA8F'" FontSize="16" Foreground="inherit" /></button>
          <button id="show-desktop" type="button" :ToolTipService.ToolTip="text('Show desktop', '显示桌面')" :aria-label="text('Show desktop', '显示桌面')" @click="desktop" />
        </div>
      </div>
    </Border>
    <Flyout ref="previews" Placement="Top" :FlyoutPresenterStyle="{Padding: 0, MaxWidth: 1200}" :AllowFocusOnInteraction="false">
      <div v-if="seen" class="previews" @pointerenter="later(() => {}, 0)" @pointerleave="leave" @mousedown.prevent>
        <Preview v-for="w in seen.windows" :key="w.id" :window="w" @choose="choose(w)" @shut="shut(w), seen.windows.length > 1 || hide()" />
      </div>
    </Flyout>
    <MenuFlyout ref="menu" Placement="Top" @Closing="keys.focus({preventScroll: true})">
      <template v-for="(item, i) in items" :key="i">
        <MenuFlyoutItem v-if="item" :Text="item[0]" :Icon="item[1]" @Click="item[2]()" />
        <MenuFlyoutSeparator v-else />
      </template>
    </MenuFlyout>
    <Start ref="start" :programs="now.programs" :pins="now.pins" :at="() => above" @open="started = $event" />
    <ToolTipService />
  </div>
</template>

<style scoped>
#taskbar { position: fixed; left: 0; right: 0; bottom: 0; height: 48px; color: var(--TextFillColorPrimaryBrush); user-select: none; -webkit-user-select: none; touch-action: manipulation; -webkit-touch-callout: none }
.spot { position: absolute; top: 3px; bottom: 0; width: 1px; pointer-events: none }  /* where a menu for the empty part goes */
.above { position: absolute; inset: -8px 0 0; pointer-events: none }  /* Start keeps away from the taskbar */
.row { box-sizing: border-box; display: grid; grid-template-columns: minmax(0, 1fr) auto minmax(max-content, 1fr); width: 100%; height: 48px; border-top: 1px solid var(--SurfaceStrokeColorDefaultBrush) }
.programs { grid-column: 2; display: flex; gap: 4px; padding-top: 3px; min-width: 0; overflow: auto hidden; scrollbar-width: none }
.item { position: relative; flex: none; width: 40px; height: 40px }
.over { position: absolute; inset: -12px 0 0; pointer-events: none }  /* what opens over a button keeps that far away */
.item img { width: 24px; height: 24px; display: block }
.logo { width: 24px; height: 24px }
/* What a button is on: its own, or one in front of another when it has some windows. */
.program :deep(.win-btn) { position: relative; background: none !important; border-color: transparent !important }
.program u { position: absolute; inset: 0; border-radius: 4px; box-sizing: border-box; border: 1px solid transparent; pointer-events: none }
.program.many u { width: 35px }
.program.many u + u { left: 37px; width: 3px; border-radius: 0 4px 4px 0; border-left: 0 }
.started :deep(.win-btn) { background: var(--SubtleFillColorSecondaryBrush) }
.program.front u, .program:hover u { background: var(--SubtleFillColorSecondaryBrush); border-color: #ffffff12 #ffffff08 #ffffff08 }
.program.front:hover u { background: var(--ControlFillColorSecondaryBrush, #ffffff15) }
.program:active u { background: var(--SubtleFillColorTertiaryBrush) }
.program i { position: absolute; left: 50%; bottom: 1px; width: 6px; height: 3px; border-radius: 1.5px; background: var(--ControlStrongFillColorDefaultBrush); translate: -50%; transition: width .167s, background .083s; pointer-events: none }
.front i { width: 16px; background: var(--AccentFillColorDefaultBrush) }
#search { flex: none; display: flex; align-items: center; gap: 10px; box-sizing: border-box; width: 220px; height: 32px; margin: 4px 0 0 1px; padding: 0 11px; border: 0; border-radius: 16px; background: #ffffff25; box-shadow: inset 0 0 0 1px #ffffff06, inset 0 1px #ffffff20;
          color: var(--TextFillColorSecondaryBrush); font: 14px/20px var(--ContentControlThemeFontFamily) }
#search:hover { background: #ffffff2e }
#search:active { background: #ffffff1a }
.corner { grid-column: 3; justify-self: end; display: flex; padding-top: 3px }
.corner button { box-sizing: border-box; height: 40px; border: 0; padding: 0; border-radius: 4px; background: none; color: inherit; font: inherit }
.corner button:hover { background: var(--SubtleFillColorSecondaryBrush) }
.corner button:active { background: var(--SubtleFillColorTertiaryBrush) }
.corner button:focus-visible, #search:focus-visible { outline: 2px solid var(--SystemControlFocusVisualPrimaryBrush); outline-offset: -2px }
.tray { width: 32px; display: grid; place-items: center }
.tray img { width: 16px; height: 16px }
.corner #clock { margin-left: 4px; padding: 0 4px; font: 12px/16px var(--ContentControlThemeFontFamily); text-align: right; font-variant-numeric: tabular-nums; white-space: nowrap }
.corner #notes { width: 24px; margin: 0 4px; display: grid; place-items: center }
#notes.unread { color: var(--AccentFillColorDefaultBrush) }
.corner #show-desktop { position: relative; width: 12px; height: 47px; margin-top: -3px; border-radius: 0; background: none }
#show-desktop:hover::after { content: ''; position: absolute; left: 5px; top: 15px; width: 1px; height: 16px; background: var(--ControlStrongFillColorDefaultBrush) }
.previews { display: flex; padding: 4px; max-width: calc(100vw - 24px); overflow-x: auto }
@media (max-width: 640px) {
  .row { grid-template-columns: 0 minmax(0, 1fr) max-content; padding-left: 4px }
  #search { display: none }
}
</style>
