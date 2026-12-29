<script>
const text = window.webntText;
</script>

<script setup>
// The programs of the Start menu, each of which opens in a tab of its own, and those that are open: web/desktop/apps.py has the
// other side. They are links, so that no browser takes the tabs for advertising; "opener" lets a tab close itself with its program.
import {computed, ref, shallowRef} from 'vue';
import {AcrylicBrush, Border, Button, FontIcon, InfoBar, ProgressRing, TextBox} from 'winuionweb';

const programs = shallowRef(null), windows = shallowRef([]), wanted = ref(''), ended = ref(''), leave = ref(), wallpaper = ref('');
const socket = new WebSocket(location.origin.replace(/^http/, 'ws') + '/apps/session');
socket.onmessage = ({data}) => {
  const now = JSON.parse(data);
  if (now.programs) programs.value = now.programs;
  if (now.wallpaper !== undefined) wallpaper.value = now.wallpaper;
  if (now.windows) windows.value = now.windows;
  if (now.taken) ended.value = text('The desktop is open in another tab.', '桌面已在另一个标签页中打开。');
  if (now.ended) ended.value = text('Windows has ended.', 'Windows 已结束运行。');
};
socket.onclose = () => { ended.value ||= text('The connection was lost.', '连接已断开。'); };

const found = computed(() => {
  const words = wanted.value.trim().toLowerCase();
  return (programs.value ?? []).filter(p => p.name.toLowerCase().includes(words));
});
const again = () => location.reload();
const options = location.search;  // of the address (?gpu=0), for the pages that this one opens, too
const settings = () => { location.href = '/settings?from=' + encodeURIComponent(location.pathname + options); };
const desktop = () => { location.href = `/${options}`; };
const shut = id => socket.send(`close ${id}`);
</script>

<template>
  <div v-if="wallpaper" id="wallpaper" :style="{backgroundImage: `url(${wallpaper})`}" />
  <!-- Mica. A browser has none for its windows, so this is the library's brush over the wallpaper, with the values that WinUI's
       MicaController has for the light theme. -->
  <Border id="mica">
    <Border.Background>
      <AcrylicBrush TintColor="#F3F3F3" :TintOpacity="0.5" :TintLuminosityOpacity="1" FallbackColor="#F3F3F3" />
    </Border.Background>
  </Border>
  <main>
    <header>
      <h1>{{ text('Programs', '程序') }}</h1>
      <form ref="leave" method="post" action="/logout" @submit.prevent>
        <Button id="desktop" :title="text('Whole desktop', '桌面模式')" :aria-label="text('Whole desktop', '桌面模式')" @Click="desktop"><FontIcon Glyph="&#xE7F4;" FontSize="16" /></Button>
        <Button id="settings" :title="text('Settings', '设置')" :aria-label="text('Settings', '设置')" @Click="settings"><FontIcon Glyph="&#xE713;" FontSize="16" /></Button>
        <Button id="logout" :title="text('Log out', '退出登录')" :aria-label="text('Log out', '退出登录')" @Click="leave.submit()"><FontIcon Glyph="&#xF3B1;" FontSize="16" /></Button>
      </form>
    </header>
    <div v-if="ended" id="ended">
      <InfoBar :IsOpen="true" :IsClosable="false" Severity="Warning" :Message="ended" />
      <Button @Click="again">{{ text('Connect here', '在这里重新连接') }}</Button>
    </div>
    <section v-if="windows.length" id="windows">
      <h2>{{ text('Open', '已打开') }}</h2>
      <ul>
        <li v-for="w in windows" :key="w.id">
          <a :href="`/app/${w.id}${options}`" target="_blank" rel="opener" :title="w.title">
            <img v-if="w.icon" :src="w.icon" alt=""><i v-else />
            <span>{{ w.title }}</span>
            <span v-if="w.open" class="soft">{{ text('in a tab', '在标签页中') }}</span>
          </a>
          <button type="button" :aria-label="text(`Close ${w.title}`, `关闭 ${w.title}`)" @click="shut(w.id)"><FontIcon Glyph="&#xE711;" FontSize="12" /></button>
        </li>
      </ul>
    </section>
    <section id="programs">
      <div class="head">
        <h2>{{ text('All programs', '所有程序') }}</h2>
        <TextBox v-if="programs" v-model:Text="wanted" :PlaceholderText="text('Search', '搜索程序')" Width="220" />
      </div>
      <p v-if="!programs && !ended" class="soft wait"><ProgressRing :IsActive="true" Width="20" Height="20" MinWidth="20" MinHeight="20" />{{ text('Reading the Start menu…', '正在读取开始菜单…') }}</p>
      <p v-else-if="programs && !found.length" class="soft">{{ text('No program has this name.', '没有找到这个程序。') }}</p>
      <div class="grid">
        <a v-for="p in found" :key="p.id" :href="`/app/start/${p.id}${options}`" target="_blank" rel="opener" :title="p.name">
          <img v-if="p.icon" :src="p.icon" alt=""><i v-else />
          <span>{{ p.name }}</span>
        </a>
      </div>
    </section>
  </main>
</template>

<style scoped>
#wallpaper { position: fixed; inset: 0; background: center / cover }
#mica { position: fixed; inset: 0 }
main { position: relative; box-sizing: border-box; max-width: 960px; margin: 0 auto; padding: 32px 20px 48px }
header, .head { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: 12px }
form { display: flex; gap: 8px }
h2 { margin: 0; font-size: 14px; line-height: 20px; font-weight: 600 }
section { margin-top: 28px }
#ended { display: grid; gap: 8px; justify-items: start; margin-top: 20px }
ul { list-style: none; margin: 12px 0 0; padding: 0 0 8px; display: flex; gap: 8px; overflow-x: auto; scrollbar-width: thin }
li { position: relative; flex: none; width: 136px; border-radius: 4px; box-sizing: border-box; border: 1px solid var(--CardStrokeColorDefaultBrush); background: var(--CardBackgroundFillColorDefaultBrush) }
li a { display: grid; justify-items: center; align-content: start; gap: 8px; height: 100%; box-sizing: border-box; padding: 24px 8px 12px; text-align: center }
li a span { max-width: 100%; font-size: 12px; line-height: 16px; overflow-wrap: anywhere; display: -webkit-box; -webkit-box-orient: vertical; -webkit-line-clamp: 2; overflow: hidden }
li button { position: absolute; top: 0; right: 0; width: 32px; height: 32px; padding: 0; border: 0; border-radius: 4px; background: none; color: inherit; cursor: pointer }
li img, li i { width: 48px; height: 48px }
a { color: inherit; text-decoration: none; border-radius: 4px }
a:hover, li button:hover { background: var(--SubtleFillColorSecondaryBrush) }
a:focus-visible, li button:focus-visible { outline: 2px solid var(--FocusStrokeColorOuterBrush, #000); outline-offset: -2px }
.wait { display: flex; align-items: center; gap: 12px; margin-top: 16px }
.grid { display: grid; grid-template-columns: repeat(auto-fill, minmax(112px, 1fr)); gap: 4px; margin-top: 12px }
.grid a { display: grid; justify-items: center; align-content: start; gap: 8px; padding: 14px 6px 10px; text-align: center }
.grid img, .grid i { width: 40px; height: 40px }
.grid span { font-size: 12px; line-height: 16px; overflow-wrap: anywhere; display: -webkit-box; -webkit-box-orient: vertical; -webkit-line-clamp: 2; overflow: hidden }
i { border-radius: 4px; background: var(--ControlFillColorSecondaryBrush) }
</style>
