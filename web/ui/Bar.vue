<script>
const text = window.webntText;
</script>

<script setup>
// Over the desktop: comes down when the pointer is at the upper edge, in the middle, where windows seldom have a button.
import {computed, ref} from 'vue';
import {Button} from 'winuionweb';

const leave = ref(), full = ref(false), can = document.fullscreenEnabled;
document.addEventListener('fullscreenchange', () => { full.value = !!document.fullscreenElement; });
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
// A tab that shows one program (web/desktop/app.js) has another way out than the desktop.
const tab = location.pathname.startsWith('/app/');
const programs = () => { location.href = '/apps'; };
const line = ref(window.webntLine);
addEventListener('webnt-line', () => { line.value = window.webntLine; });
const away = computed(() => {
  if (!line.value) return '';
  const {away, busy} = line.value;
  return text(`Network: ${away} ms`, `网络延迟：${away} 毫秒`) + (busy < 0 ? '' : text(` · Server's processor: ${busy} %`, ` · 服务器处理器：${busy}%`));
});
// A finger cannot be held over the edge: there the bar is to be seen for a while at the beginning.
const shown = ref(matchMedia('(pointer: coarse)').matches);
setTimeout(() => { shown.value = false; }, 10000);
async function toggle() {
  if (document.fullscreenElement) await document.exitFullscreen();
  else {
    await document.documentElement.requestFullscreen({navigationUI: 'hide'});
    // The Windows key, Alt+Tab and Escape go to the desktop too, where the browser can do that. Escape held leaves.
    navigator.keyboard?.lock?.().catch(() => {});
  }
  document.getElementById('keys').focus({preventScroll: true});
}
</script>

<template>
  <div class="edge" :class="{shown}">
    <form ref="leave" class="bar" method="post" action="/logout" @submit.prevent>
      <span v-if="drawn" id="card">{{ drawn }}</span>
      <span v-if="away" id="line">{{ away }}</span>
      <Button id="apps" @Click="programs">{{ tab ? text('All programs', '程序列表') : text('A tab for each program', '每个程序一个标签页') }}</Button>
      <Button v-if="can" id="full" @Click="toggle">{{ full ? text('Leave full screen', '退出全屏') : text('Full screen', '全屏') }}</Button>
      <Button id="logout" @Click="leave.submit()">{{ text('Log out', '退出登录') }}</Button>
    </form>
  </div>
</template>

<style scoped>
.edge { position: fixed; top: 0; left: 50%; width: max-content; max-width: 100vw; transform: translate(-50%, calc(-100% + 5px)); padding-bottom: 5px; transition: transform .15s }
.edge:hover, .edge:focus-within, .shown { transform: none; translate: -50% 0 }
.bar { display: flex; flex-wrap: wrap; justify-content: center; align-items: center; color: #fff; font: 13px system-ui, sans-serif; white-space: nowrap; gap: 6px; padding: 6px; border-radius: 0 0 8px 8px; background: #2c2c2c }
.edge:hover .bar, .edge:focus-within .bar, .shown .bar { box-shadow: 0 8px 16px rgba(0, 0, 0, .26) }
@media (prefers-reduced-motion: reduce) { .edge { transition: none } }
</style>
