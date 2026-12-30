<script>
const text = window.webntText;
</script>

<script setup>
// Over the desktop, at one of its sides: a ball that says how many pictures a second there are. It goes where it is dragged and from
// there to the nearer side. A click on it opens what there is to do and to know.
import {computed, onMounted, reactive, ref} from 'vue';
import {Border, Button, Flyout, StackPanel, TextBlock, ToggleSwitch} from 'winuionweb';
import Files from './Files.vue';
import {moving, send, take_dropped} from './files.js';

const kSize = 52, kEdge = 6, kStill = 6;  // pixels: how large it is, how far from the side, and how far a click may move
const keys = document.getElementById('keys');

// The desktop, or a tab of the browser to each program (gateway.py: /apps and /app/...).
const tab = location.pathname.startsWith('/app/');

// ---- where it is ----
const kBar = tab ? 0 : 48;  // the taskbar (Taskbar.vue), which it does not rest on
const lowest = () => innerHeight - kBar - kSize;
const clamp = (v, least, most) => Math.max(least, Math.min(Math.max(least, most), v));
const place = reactive({right: true, down: 0.4, x: 0, y: 0});
try { Object.assign(place, JSON.parse(localStorage.getItem('dockernt-ball') ?? '{}')); } catch { /* there is no storage */ }
const dragged = ref(false), open = ref(false), quiet = ref(false), panel = ref(), ball = ref();
function settle() {
  place.x = place.right ? innerWidth - kSize - kEdge : kEdge;
  place.y = clamp(lowest() * place.down, kEdge, lowest() - kEdge);
}
settle();
addEventListener('resize', settle);
let press = null, resting = 0, moved = false;
function rest() {
  quiet.value = false;
  clearTimeout(resting);
  resting = setTimeout(() => { quiet.value = true; }, 3000);
}
rest();
function down(event) {
  if (event.button) return;
  event.currentTarget.setPointerCapture(event.pointerId);
  moved = false;
  press = {id: event.pointerId, x: event.clientX, y: event.clientY, left: place.x, top: place.y};
  rest();
}
function move(event) {
  if (event.pointerId !== press?.id) return;
  const dx = event.clientX - press.x, dy = event.clientY - press.y;
  if (!dragged.value && Math.hypot(dx, dy) < kStill) return;
  dragged.value = moved = true;
  if (open.value) panel.value.Hide(false);
  place.x = clamp(press.left + dx, 0, innerWidth - kSize);
  place.y = clamp(press.top + dy, 0, innerHeight - kSize);
}
function up(event) {
  if (event.pointerId !== press?.id) return;
  press = null;
  rest();
  if (!dragged.value) return;
  dragged.value = false;
  place.right = place.x + kSize / 2 > innerWidth / 2;
  place.down = clamp(place.y / Math.max(1, lowest()), 0, 1);
  settle();
  try { localStorage.setItem('dockernt-ball', JSON.stringify({right: place.right, down: place.down})); } catch { /* there is no storage */ }
}

// ---- what it opens ----
// On the click, which comes last of all: on pointerup, what opens would be under the finger when its click arrives.
const clicked = () => { if (!moved) toggle_panel(); };
async function toggle_panel() {
  if (open.value) return panel.value.Hide(false);
  if (!moving.length) files.value = false;
  await show_panel();
}
async function show_panel() {
  open.value = true;
  await panel.value.ShowAt(ball.value, {Placement: place.right ? 'Left' : 'Right'});
}
function closed() {
  open.value = false;
  rest();
  setTimeout(() => {  // the menu in it gives the focus back to its button first
    const has = document.activeElement;
    if (!open.value && (!has || has === document.body || has === ball.value || has.closest('#panel'))) keys.focus({preventScroll: true});
  });
}
function close() {
  panel.value.Hide(false);
  keys.focus({preventScroll: true});
}

// The shared folder, in the place of the rest.
const shares = ref(false), files = ref(false), folder = ref('');
take_dropped(async dropped => {
  if (!shares.value) return;
  send(dropped, files.value ? folder.value : '');
  files.value = true;
  if (!open.value) await show_panel();
});

const full = ref(false), can = document.fullscreenEnabled;
const go = path => location.assign(path + location.search);
const settings = () => location.assign('/settings?from=' + encodeURIComponent(location.pathname + location.search));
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
function turn_typing(on) {
  if (on === typing.value) return;
  panel.value.Hide(false);
  window.webntTyping.turn(on);
}
const saving = ref(window.webntSaving.on);
function turn_saving(on) {
  if (on === saving.value) return;
  saving.value = on;
  window.webntSaving.turn(on);
}

// ---- what it says ----
const fps = ref(0);
addEventListener('webnt-fps', event => { fps.value = event.detail; });
// Who draws, as web/desktop/desktop.js says it.
const card = ref(window.webntCard);
addEventListener('webnt-card', () => { card.value = window.webntCard; });
const drawn = computed(() => {
  switch (card.value?.card) {
  case 'ready': return card.value.programs ? text(`Draws for ${card.value.programs}`, `正在绘制 ${card.value.programs} 个程序`) : text('Ready, no program uses it', '可用，还没有程序使用');
  case 'off': return text('Turned off (gpu=0)', '已关闭（gpu=0）');
  case 'insecure': return text('Needs HTTPS', '需要用 HTTPS 打开');
  case 'unsupported': return text('This browser has no WebGPU', '这个浏览器不支持 WebGPU');
  case 'none': return text('The browser offers none', '浏览器没有提供显卡');
  }
  return '';
});
// The ways that pictures, sound and input take, each by itself: the user's choice, and what of it there is.
const WAYS = [['auto', text('Automatic', '自动')], ['direct', text('UDP, direct', 'UDP 直连')], ['relay', text('UDP, relayed', 'UDP 中转')], ['tcp', 'TCP']];
const OF = [['pictures', text('Way for pictures', '画面的线路')], ['sound', text('Way for sound', '声音的线路')], ['input', text('Way for mouse and keyboard', '键鼠的线路')]];
const ways = () => Object.fromEntries(OF.map(([what]) => {
  const {chosen, able, relay, now, late} = window.webntWays[what];
  return [what, {chosen, able, relay, now: late ? '' : now}];
}));
const way = ref(ways());
addEventListener('webnt-line', () => { way.value = ways(); });
const can_go = ({relay, able}, id) => id === 'relay' ? relay : id !== 'direct' || able;
function turn_way(what, id) {
  window.webntWays[what].turn(id);
  way.value = ways();
}
const goes = ({now}) => now === 'relay' ? text('UDP, relayed', 'UDP（中转）') : now ? 'UDP' : 'TCP';
const line = ref(window.webntLine);
addEventListener('webnt-line', () => { line.value = window.webntLine; });
const amount = n => n >= 1e6 ? `${(n / 1e6).toFixed(1)} MB/s` : `${Math.round(n / 1e3)} KB/s`;
const size = ref('');
const measure = () => { size.value = window.webntScreen ?? ''; };
addEventListener('webnt-screen', measure);
onMounted(measure);
// What runs here, for pictures of it that people send.
const made = ref('');
fetch('/state').then(r => r.json()).then(state => { made.value = state.made ?? '', shares.value = !!state.files; }).catch(() => {});
const leave = ref();
const facts = computed(() => [
  ['fps', text('Pictures a second', '帧率'), `${fps.value} FPS`],
  ['line', 'Ping', line.value && `${line.value.away} ms`],
  ['pictures', text('Pictures', '画面连接'), goes(way.value.pictures)],
  ['voice', text('Sound', '声音连接'), goes(way.value.sound)],
  ['way', text('Mouse, keyboard', '键鼠连接'), goes(way.value.input)],
  ['rate', text('Download', '下载流量'), line.value && amount(line.value.rate)],
  ['card', text('GPU', 'GPU 状态'), drawn.value],
  ['lost', text('GPU was lost', '显卡中途丢失'), card.value?.losses?.times && text(`${card.value.losses.times} times: ${card.value.losses.why}`, `${card.value.losses.times} 次：${card.value.losses.why}`)],
  ['busy', text("Server's processor", '服务器处理器'), line.value?.busy >= 0 && `${line.value.busy}%`],
  ['size', text('Screen', '画面'), size.value],
  ['made', text('Version', '版本'), made.value],
].filter(([, , value]) => value));
</script>

<template>
  <!-- It does not take the focus when it opens: no ring around a switch for a finger, and the keyboard stays as it is. -->
  <Flyout ref="panel" :AllowFocusOnInteraction="false" @Closed="closed">
    <StackPanel v-if="files" id="panel" Width="304">
      <Files v-model:path="folder" :shown="open" @back="files = false" />
    </StackPanel>
    <StackPanel v-else id="panel" :Spacing="16" Width="264">
      <div class="facts">
        <template v-for="[id, name, value] in facts" :key="id">
          <TextBlock :Text="name" Foreground="{ThemeResource TextFillColorSecondaryBrush}" />
          <TextBlock :id="id" :Text="value" TextWrapping="Wrap" />
        </template>
      </div>
      <ToggleSwitch v-if="touched" id="typing" :Header="text('Touch keyboard', '触摸键盘')" :IsOn="typing" :OnContent="text('On', '开')" :OffContent="text('Off', '关')" @update:IsOn="turn_typing" />
      <ToggleSwitch id="saving" :Header="text('Save mobile data', '移动数据优化')" :IsOn="saving" :OnContent="text('On', '开')" :OffContent="text('Off', '关')" @update:IsOn="turn_saving" />
      <StackPanel v-for="[what, title] in OF.filter(([what]) => way[what].able)" :key="what" :Spacing="8">
        <TextBlock :Text="title" />
        <DropDownButton :id="`ways-${what}`" :Content="WAYS.find(([id]) => id === way[what].chosen)[1]">
          <DropDownButton.Flyout>
            <MenuFlyout Placement="BottomEdgeAlignedLeft">
              <RadioMenuFlyoutItem v-for="[id, name] in WAYS" :key="id" :GroupName="`ways-${what}`" :IsChecked="id === way[what].chosen" :IsEnabled="can_go(way[what], id)"
                                   :Text="id === 'relay' && !way[what].relay ? `${name}${text(' (not set up)', '（未配置）')}` : name" @Click="turn_way(what, id)" />
            </MenuFlyout>
          </DropDownButton.Flyout>
        </DropDownButton>
      </StackPanel>
      <form ref="leave" class="buttons" method="post" action="/logout" @submit.prevent>
        <Button v-if="can" id="full" @Click="toggle_full">{{ full ? text('Leave full screen', '退出全屏') : text('Full screen', '全屏') }}</Button>
        <Button v-if="shares" id="share" @Click="files = true">{{ text('Shared folder', '共享文件夹') }}</Button>
        <Button id="apps" @Click="go('/apps')">{{ tab ? text('All programs', '全部程序') : text('Tabs mode', '多标签页模式') }}</Button>
        <Button v-if="tab" id="desktop" @Click="go('/')">{{ text('Desktop mode', '桌面模式') }}</Button>
        <Button id="settings" @Click="settings">{{ text('Settings', '设置') }}</Button>
        <Button id="logout" @Click="leave.submit()">{{ text('Log out', '退出登录') }}</Button>
      </form>
    </StackPanel>
  </Flyout>
  <!-- It never takes the focus from what the keyboard types into. -->
  <button id="ball" ref="ball" type="button" :class="{dragged, quiet: quiet && !open}" :style="{transform: `translate(${place.x}px, ${place.y}px)`}"
          :aria-expanded="open" :aria-label="text('Controls', '控制')" @pointerdown="down" @pointermove="move" @pointerup="up" @pointercancel="up"
          @click="clicked" @mousedown.prevent @contextmenu.prevent>
    <Border Width="52" Height="52" CornerRadius="26" BorderThickness="1" BorderBrush="{ThemeResource SurfaceStrokeColorFlyoutBrush}"
            Background="{ThemeResource AcrylicBackgroundFillColorDefaultBrush}">
      <StackPanel HorizontalAlignment="Center" VerticalAlignment="Center">
        <TextBlock :Text="String(fps)" Style="{ThemeResource BodyStrongTextBlockStyle}" HorizontalAlignment="Center" />
        <TextBlock Text="FPS" Style="{ThemeResource CaptionTextBlockStyle}" Foreground="{ThemeResource TextFillColorSecondaryBrush}" HorizontalAlignment="Center" />
      </StackPanel>
    </Border>
  </button>
</template>

<style scoped>
/* Only where things are: how they look is the library's. */
#ball { position: fixed; left: 0; top: 0; padding: 0; border: 0; border-radius: 50%; background: none; color: inherit; font: inherit; cursor: pointer; touch-action: none; user-select: none; -webkit-user-select: none; -webkit-tap-highlight-color: transparent; transition: transform .25s cubic-bezier(0, 0, 0, 1), opacity .25s }
#ball.dragged { transition: opacity .1s }
#ball.quiet { opacity: .5 }
#ball:hover, #ball:focus-visible { opacity: 1 }
.facts { display: grid; grid-template-columns: max-content 1fr; gap: 4px 16px }
.buttons { display: flex; flex-wrap: wrap; gap: 8px }
@media (prefers-reduced-motion: reduce) { #ball { transition: none } }
</style>
