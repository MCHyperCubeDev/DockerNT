<script>
const text = window.webntText;
</script>

<script setup>
// Over the desktop, at one of its sides: a ball that says how many pictures a second there are. It goes where it is dragged and from
// there to the nearer side. A click on it opens what there is to do and to know.
import {computed, nextTick, onMounted, reactive, ref} from 'vue';
import {Button} from 'winuionweb';

const kSize = 52, kEdge = 6, kStill = 6;  // pixels: how large it is, how far from the side, and how far a click may move
const keys = document.getElementById('keys');

// ---- where it is ----
const clamp = (v, least, most) => Math.max(least, Math.min(Math.max(least, most), v));
const place = reactive({right: true, down: 0.4, x: 0, y: 0});
try { Object.assign(place, JSON.parse(localStorage.getItem('dockernt-ball') ?? '{}')); } catch { /* there is no storage */ }
const dragged = ref(false), open = ref(false), quiet = ref(false), panel = ref(), spot = reactive({x: 0, y: 0});
function settle() {
  place.x = place.right ? innerWidth - kSize - kEdge : kEdge;
  place.y = clamp((innerHeight - kSize) * place.down, kEdge, innerHeight - kSize - kEdge);
  if (open.value) beside();
}
settle();
addEventListener('resize', settle);
let press = null, resting = 0;
function rest() {
  quiet.value = false;
  clearTimeout(resting);
  resting = setTimeout(() => { quiet.value = true; }, 3000);
}
rest();
function down(event) {
  if (event.button) return;
  event.currentTarget.setPointerCapture(event.pointerId);
  press = {id: event.pointerId, x: event.clientX, y: event.clientY, left: place.x, top: place.y};
  rest();
}
function move(event) {
  if (event.pointerId !== press?.id) return;
  const dx = event.clientX - press.x, dy = event.clientY - press.y;
  if (!dragged.value && Math.hypot(dx, dy) < kStill) return;
  dragged.value = true;
  open.value = false;
  place.x = clamp(press.left + dx, 0, innerWidth - kSize);
  place.y = clamp(press.top + dy, 0, innerHeight - kSize);
}
function up(event) {
  if (event.pointerId !== press?.id) return;
  press = null;
  rest();
  if (!dragged.value) {
    if (event.type === 'pointerup') toggle_panel();
    return;
  }
  dragged.value = false;
  place.right = place.x + kSize / 2 > innerWidth / 2;
  place.down = clamp(place.y / Math.max(1, innerHeight - kSize), 0, 1);
  settle();
  try { localStorage.setItem('dockernt-ball', JSON.stringify({right: place.right, down: place.down})); } catch { /* there is no storage */ }
}

// ---- what it opens ----
function beside() {
  const {offsetWidth: w, offsetHeight: h} = panel.value ?? {offsetWidth: 0, offsetHeight: 0};
  spot.x = clamp(place.right ? place.x - w - 8 : place.x + kSize + 8, 8, innerWidth - w - 8);
  spot.y = clamp(place.y + kSize / 2 - h / 2, 8, innerHeight - h - 8);
}
async function toggle_panel() {
  open.value = !open.value;
  if (!open.value) return;
  await nextTick();
  beside();
}
function close() {
  open.value = false;
  rest();
  keys.focus({preventScroll: true});
}

const full = ref(false), can = document.fullscreenEnabled;
document.addEventListener('fullscreenchange', () => { full.value = !!document.fullscreenElement; });
async function toggle_full() {
  close();
  if (document.fullscreenElement) return document.exitFullscreen();
  await document.documentElement.requestFullscreen({navigationUI: 'hide'});
  // The Windows key, Alt+Tab and Escape go to the desktop too, where the browser can do that. Escape held leaves.
  navigator.keyboard?.lock?.().catch(() => {});
}

// The keyboard on the screen of a phone or a tablet (web/desktop/desktop.js).
const touched = matchMedia('(any-pointer: coarse)').matches, typing = ref(false);
addEventListener('webnt-typing', () => { typing.value = window.webntTyping.on; });
function toggle_typing() {
  open.value = false;
  rest();
  window.webntTyping.turn(!typing.value);
}

// ---- what it says ----
const fps = ref(0);
addEventListener('webnt-fps', event => { fps.value = event.detail; });
// Who draws, as web/desktop/desktop.js says it.
const card = ref(window.webntCard);
addEventListener('webnt-card', () => { card.value = window.webntCard; });
const drawn = computed(() => {
  switch (card.value?.card) {
  case 'ready': return card.value.programs ? text(`Graphics card: draws for ${card.value.programs}`, `显卡：正在绘制 ${card.value.programs} 个程序`)
                                           : text('Graphics card: ready, no program uses it', '显卡：可用，还没有程序使用');
  case 'off': return text('Graphics card: turned off (gpu=0)', '显卡：已关闭（gpu=0）');
  case 'insecure': return text('Graphics card: needs HTTPS', '显卡：需要用 HTTPS 打开');
  case 'unsupported': return text('Graphics card: this browser has no WebGPU', '显卡：这个浏览器不支持 WebGPU');
  case 'none': return text('Graphics card: the browser offers none', '显卡：浏览器没有提供显卡');
  }
  return '';
});
const line = ref(window.webntLine);
addEventListener('webnt-line', () => { line.value = window.webntLine; });
const away = computed(() => line.value ? text(`Network: ${line.value.away} ms`, `网络延迟：${line.value.away} 毫秒`) : '');
const busy = computed(() => line.value?.busy >= 0 ? text(`Server's processor: ${line.value.busy} %`, `服务器处理器：${line.value.busy}%`) : '');
const size = ref('');
const measure = () => { size.value = window.webntScreen ? text(`Screen: ${window.webntScreen}`, `画面：${window.webntScreen}`) : ''; };
addEventListener('webnt-screen', measure);
onMounted(measure);
// What runs here, for pictures of it that people send.
const made = ref('');
fetch('/state').then(r => r.json()).then(state => { made.value = state.made ?? ''; }).catch(() => {});
const leave = ref();
</script>

<template>
  <div v-if="open" class="away" @pointerdown.prevent="close" @contextmenu.prevent></div>
  <div v-if="open" id="panel" ref="panel" role="dialog" aria-label="dockerNT" :style="{left: spot.x + 'px', top: spot.y + 'px'}" @keydown.esc="close">
    <div class="tiles">
      <Button v-if="touched" id="typing" @Click="toggle_typing">{{ typing ? text('Hide keyboard', '收起输入法') : text('Keyboard', '打开输入法') }}</Button>
      <Button v-if="can" id="full" @Click="toggle_full">{{ full ? text('Leave full screen', '退出全屏') : text('Full screen', '全屏') }}</Button>
      <form ref="leave" method="post" action="/logout" @submit.prevent><Button id="logout" @Click="leave.submit()">{{ text('Log out', '退出登录') }}</Button></form>
    </div>
    <p>{{ text(`Pictures a second: ${fps}`, `每秒画面：${fps}`) }}</p>
    <p v-if="away" id="line">{{ away }}</p>
    <p v-if="busy">{{ busy }}</p>
    <p v-if="drawn" id="card">{{ drawn }}</p>
    <p v-if="size" id="size">{{ size }}</p>
    <p v-if="made" id="made">dockerNT {{ made }}</p>
  </div>
  <!-- It never takes the focus from what the keyboard types into. -->
  <button id="ball" type="button" :class="{dragged, quiet: quiet && !open}" :style="{transform: `translate(${place.x}px, ${place.y}px)`}"
          :aria-expanded="open" :aria-label="text('Controls', '控制')" @pointerdown="down" @pointermove="move" @pointerup="up" @pointercancel="up"
          @mousedown.prevent @contextmenu.prevent @keydown.enter.prevent="toggle_panel" @keydown.space.prevent="toggle_panel">
    <span><b>{{ fps }}</b>FPS</span>
  </button>
</template>

<style scoped>
#ball { position: fixed; left: 0; top: 0; width: 52px; height: 52px; padding: 6px; border: 0; border-radius: 15px; background: rgba(30, 30, 30, .72); color: #fff; cursor: pointer; touch-action: none; user-select: none; -webkit-user-select: none; -webkit-tap-highlight-color: transparent; box-shadow: 0 2px 10px rgba(0, 0, 0, .35); transition: transform .28s cubic-bezier(.2, .9, .3, 1.15), opacity .4s }
#ball.dragged { transition: opacity .1s }
#ball.quiet { opacity: .45 }
#ball:hover, #ball:focus-visible { opacity: 1 }
#ball span { display: grid; align-content: center; justify-items: center; width: 40px; height: 40px; border-radius: 50%; background: rgba(255, 255, 255, .2); box-shadow: 0 0 0 3px rgba(255, 255, 255, .12); font: 8px/9px system-ui, sans-serif }
#ball b { font-size: 15px; line-height: 16px; font-variant-numeric: tabular-nums }
.away { position: fixed; inset: 0; touch-action: none }
#panel { position: fixed; box-sizing: border-box; width: max-content; max-width: min(320px, calc(100vw - 16px)); max-height: calc(100vh - 16px); overflow: auto; padding: 14px; border-radius: 14px; color: #fff; background: rgba(44, 44, 44, .96); box-shadow: 0 8px 28px rgba(0, 0, 0, .45); font: 13px/20px system-ui, sans-serif }
.tiles { display: flex; flex-wrap: wrap; gap: 8px; margin-bottom: 10px }
@media (prefers-reduced-motion: reduce) { #ball { transition: none } }
</style>
