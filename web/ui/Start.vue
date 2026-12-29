<script>
const text = window.webntText, touched = matchMedia('(pointer: coarse)').matches;
// The letter that a name goes under. Chinese ones go by how they are said: each of these is the first character of its letter.
const kFirst = [...'阿八嚓哒妸发旮哈讥咔垃妈拿噢妑七呥扨它穵夕丫帀'], kLetters = 'ABCDEFGHJKLMNOPQRSTWXYZ', chinese = new Intl.Collator('zh-Hans-CN');
const letter_of = name => {
  const c = name.trim()[0]?.toUpperCase() ?? '';
  if (/[A-Z]/.test(c)) return c;
  if (!/\p{Script=Han}/u.test(c)) return '#';
  return kLetters[Math.max(0, kFirst.findLastIndex(first => chinese.compare(first, c) <= 0))];
};
</script>

<script setup>
// Start, as in Windows 11 25H2 (its measures: tests/win11): a field to search in, what is pinned and all programs on one page, and the
// power button.
import {computed, nextTick, ref, watch} from 'vue';
import {Button, Flyout, FontIcon, MenuFlyout, ProgressRing, ScrollViewer, TextBox} from 'winuionweb';
import {act} from './Taskbar.vue';

const keys = document.getElementById('keys');  // Windows has the keyboard again when Start goes
const props = defineProps({programs: {type: Array, default: null}, pins: {type: Array, default: () => []}, at: {type: Function, required: true}});
const emit = defineEmits(['open']);
const flyout = ref(), wanted = ref(''), more = ref(false), chosen = ref(0), body = ref();

const words = computed(() => wanted.value.trim().toLowerCase());
const pinned = computed(() => props.pins.map(id => props.programs?.find(p => p.id === id)).filter(Boolean));
const listed = computed(() => {
  if (!words.value) return props.programs ?? [];
  const begins = p => p.name.toLowerCase().startsWith(words.value) ? 0 : 1;
  return (props.programs ?? []).filter(p => p.name.toLowerCase().includes(words.value) || p.target.includes(words.value)).sort((a, b) => begins(a) - begins(b));
});
watch(words, () => { chosen.value = 0; });

// All of them, by letter.
const lettered = computed(() => {
  const all = new Map();
  for (const p of props.programs ?? []) {
    const letter = letter_of(p.name);
    if (!all.has(letter)) all.set(letter, []);
    all.get(letter).push(p);
  }
  return [...all].sort(([a], [b]) => a < b ? -1 : 1).map(([letter, programs]) => ({letter, programs: programs.sort((a, b) => chinese.compare(a.name, b.name))}));
});
// It is larger on a large screen.
const large = matchMedia('(min-width: 1200px) and (min-height: 900px)'), wide = ref(large.matches);
large.addEventListener('change', () => { wide.value = large.matches; });
const grid = ref(false), view = ref(), views = ref();
try { grid.value = localStorage.getItem('dockernt-start') === 'grid'; } catch { /* there is no storage */ }
function look(as_grid) {
  grid.value = as_grid;
  try { localStorage.setItem('dockernt-start', as_grid ? 'grid' : 'list'); } catch { /* there is no storage */ }
}

const open = () => !!flyout.value?.IsOpen;
function hide() { flyout.value.Hide(); }
async function toggle() {
  if (open()) return hide();
  wanted.value = '';
  more.value = false;
  await nextTick();
  flyout.value.ShowAt(props.at(), {Placement: 'Top'});
}
defineExpose({toggle, open});

function launch(program) {
  hide();
  act('start', program.id);
}
function key(event) {
  if (event.isComposing) return;
  if (event.key === 'Meta' || event.key === 'Escape') hide();
  else if (words.value && (event.key === 'ArrowDown' || event.key === 'ArrowUp')) {
    chosen.value = Math.max(0, Math.min(listed.value.length - 1, chosen.value + (event.key === 'ArrowDown' ? 1 : -1)));
    nextTick(() => body.value?.querySelector('.chosen')?.scrollIntoView({block: 'nearest'}));
  } else if (event.key === 'Enter' && words.value && event.target.tagName === 'INPUT' && listed.value.length) launch(listed.value[chosen.value]);
  else return;
  event.preventDefault();
}

const menu = ref(), about = ref(null), power = ref(), off = ref();
async function of_program(event, program) {
  const place = event.currentTarget;
  about.value = program;
  await nextTick();
  menu.value.ShowAt(place, {Placement: 'Bottom'});
}
const is_pinned = computed(() => about.value && props.pins.includes(about.value.id));
function end(how) {
  hide();
  act(how);
}
</script>

<template>
  <Flyout ref="flyout" Placement="Top" @Opening="emit('open', true)" @Closing="emit('open', false), keys.focus({preventScroll: true})" :AllowFocusOnInteraction="!touched"
          :FlyoutPresenterStyle="{Padding: 0, Width: wide ? 834 : 642, MaxWidth: 834, MaxHeight: 900, Background: '{ThemeResource AcrylicBackgroundFillColorBaseBrush}', BorderBrush: 'var(--SurfaceStrokeColorDefaultBrush)', CornerRadius: 8, 'ScrollViewer.VerticalScrollMode': 'Disabled', 'ScrollViewer.VerticalScrollBarVisibility': 'Disabled'}">
    <div id="start-menu" @keydown="key" @contextmenu.prevent>
      <div class="search">
        <TextBox v-model:Text="wanted" :PlaceholderText="text('Search for apps', '搜索应用')" HorizontalAlignment="Stretch" CornerRadius="16" Padding="42,5,12,6" />
        <FontIcon class="glass" :Glyph="'\uE721'" FontSize="16" />
      </div>
      <ScrollViewer class="body" VerticalScrollBarVisibility="Auto" :IsVerticalScrollChainingEnabled="false" Background="var(--LayerOnAcrylicFillColorDefaultBrush, #ffffff09)">
        <div ref="body" class="page">
          <p v-if="!programs" class="wait"><ProgressRing :IsActive="true" Width="20" Height="20" MinWidth="20" MinHeight="20" />{{ text('Reading the programs…', '正在读取程序…') }}</p>
          <template v-else-if="words">
            <p v-if="!listed.length" class="wait">{{ text('No results', '没有找到结果') }}</p>
            <template v-else>
              <div class="title"><h2>{{ text('Best match', '最佳匹配') }}</h2></div>
              <div class="list">
                <button v-for="(p, i) in listed" :key="p.id" type="button" :class="{chosen: i === chosen}" @click="launch(p)" @contextmenu.prevent="of_program($event, p)">
                  <img v-if="p.icon" :src="p.icon" alt=""><span>{{ p.name }}</span>
                </button>
              </div>
            </template>
          </template>
          <template v-else>
            <div class="title">
              <h2>{{ text('Pinned', '已固定') }}</h2>
              <Button v-if="pinned.length > (wide ? 16 : 12)" id="more" Style="SubtleButtonStyle" :Padding="'8,5,8,6'" @Click="more = !more">{{ more ? text('Show less', '显示更少') : text('Show all', '全部显示') }}</Button>
            </div>
            <div id="pinned" class="tiles">
              <button v-for="p in more ? pinned : pinned.slice(0, (wide ? 16 : 12))" :key="p.id" type="button" :title="p.name" @click="launch(p)" @contextmenu.prevent="of_program($event, p)">
                <img v-if="p.icon" :src="p.icon" alt=""><span>{{ p.name }}</span>
              </button>
            </div>
            <div class="title">
              <h2>{{ text('All', '全部') }}</h2>
              <div ref="view"><Button id="view-as" Style="SubtleButtonStyle" :Padding="'8,5,8,6'" @Click="views.ShowAt(view, {Placement: 'Bottom'})"><span class="view-as">{{ grid ? text('View: Grid', '视图: 网格') : text('View: List', '视图: 列表') }}<FontIcon :Glyph="'\uE70D'" FontSize="10" /></span></Button></div>
            </div>
            <div id="everything">
              <template v-for="g in lettered" :key="g.letter">
                <h3>{{ g.letter }}</h3>
                <div :class="grid ? 'tiles' : 'list'">
                  <button v-for="p in g.programs" :key="p.id" type="button" :title="p.name" @click="launch(p)" @contextmenu.prevent="of_program($event, p)">
                    <img v-if="p.icon" :src="p.icon" alt=""><span>{{ p.name }}</span>
                  </button>
                </div>
              </template>
            </div>
          </template>
        </div>
      </ScrollViewer>
      <div class="foot">
        <div ref="power"><Button id="power" Style="SubtleButtonStyle" Width="40" Height="40" Padding="0" :aria-label="text('Power', '电源')" @Click="off.ShowAt(power, {Placement: 'Top'})"><FontIcon :Glyph="'\uE7E8'" FontSize="16" /></Button></div>
      </div>
      <MenuFlyout ref="menu">
        <MenuFlyoutItem :Text="is_pinned ? text('Unpin from Start', '从“开始”屏幕取消固定') : text('Pin to Start', '固定到“开始”屏幕')" :Icon="{Glyph: is_pinned ? '\uE77A' : '\uE718'}" @Click="act(is_pinned ? 'unpin' : 'pin', about.id)" />
      </MenuFlyout>
      <MenuFlyout ref="views">
        <MenuFlyoutItem :Text="text('Grid', '网格')" @Click="look(true)" />
        <MenuFlyoutItem :Text="text('List', '列表')" @Click="look(false)" />
      </MenuFlyout>
      <MenuFlyout ref="off">
        <MenuFlyoutItem :Text="text('Shut down', '关机')" :Icon="{Glyph: '\uE7E8'}" @Click="end('off')" />
        <MenuFlyoutItem :Text="text('Restart', '重启')" :Icon="{Glyph: '\uE777'}" @Click="end('restart')" />
      </MenuFlyout>
    </div>
  </Flyout>
</template>

<style scoped>
#start-menu { display: flex; flex-direction: column; width: 100%; height: min(862px, calc(100vh - 110px)); color: var(--TextFillColorPrimaryBrush); font: 12px/16px var(--ContentControlThemeFontFamily); user-select: none; -webkit-user-select: none; -webkit-touch-callout: none }
.search { position: relative; flex: none; box-sizing: border-box; height: 64px; padding: 16px 32px; border-bottom: 1px solid var(--CardStrokeColorDefaultBrush) }
.search :deep(.win-textbox-focus-border::after) { display: none }
.glass { position: absolute; left: 47px; top: 24px; pointer-events: none }
.title { display: flex; align-items: center; justify-content: space-between; height: 64px; padding: 8px 23px 0 31px; box-sizing: border-box }
.tiles + .title { margin-top: 8px }
h2 { margin: 0; font-size: 14px; line-height: 20px; font-weight: 600 }
h3 { margin: 0; padding: 0 31px; font-size: 12px; line-height: 32px; font-weight: 600 }
.view-as { display: inline-flex; align-items: center; gap: 10px }
.body { min-height: 0 }
.page { padding: 0 32px 16px }
.tiles { display: grid; grid-template-columns: repeat(auto-fill, 96px); justify-content: center }
button:not(.win-btn) { border: 0; border-radius: var(--ControlCornerRadius, 4px); background: none; color: inherit; font: inherit; -webkit-tap-highlight-color: transparent }
.tiles button { display: grid; justify-items: center; align-content: start; gap: 5px; width: 96px; height: 84px; padding: 12px 4px 0 }
.tiles span { width: 100%; text-align: center; display: -webkit-box; -webkit-box-orient: vertical; -webkit-line-clamp: 2; overflow: hidden }
.tiles img { width: 32px; height: 32px }
.list { display: grid; padding: 0 19px }
.list button { display: flex; align-items: center; gap: 16px; height: 40px; padding: 0 12px; text-align: left; font-size: 14px; line-height: 20px }
.list span { min-width: 0; overflow: hidden; text-overflow: ellipsis; white-space: nowrap }
.list img { width: 24px; height: 24px }
.tiles button:hover, .list button:hover, .list .chosen { background: var(--SubtleFillColorSecondaryBrush) }
.tiles button:active, .list button:active { background: var(--SubtleFillColorTertiaryBrush) }
.tiles button:focus-visible, .list button:focus-visible { outline: 2px solid var(--SystemControlFocusVisualPrimaryBrush); outline-offset: -2px }
.wait { display: flex; align-items: center; justify-content: center; gap: 12px; padding: 24px; color: var(--TextFillColorSecondaryBrush) }
.foot { flex: none; box-sizing: border-box; display: flex; justify-content: flex-end; align-items: center; height: 64px; padding: 0 52px; border-top: 1px solid var(--CardStrokeColorDefaultBrush) }
@media (max-width: 640px) {
  .search { padding: 16px }
  .search :deep(.win-textbox-focus-border::after) { display: none }
.glass { left: 31px }
  .title { padding: 8px 8px 0 16px }
  h3 { padding: 0 16px }
  .page { padding: 0 8px 8px }
  .list { padding: 0 4px }
  .foot { padding: 0 16px }
}
</style>
