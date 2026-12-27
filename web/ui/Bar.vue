<script>
const text = window.webntText;
</script>

<script setup>
// Over the desktop: comes down when the pointer is at the upper edge, in the middle, where windows seldom have a button.
import {ref} from 'vue';
import {Button} from 'winuionweb';

const leave = ref(), full = ref(false), can = document.fullscreenEnabled;
document.addEventListener('fullscreenchange', () => { full.value = !!document.fullscreenElement; });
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
  <div class="edge">
    <form ref="leave" class="bar" method="post" action="/logout" @submit.prevent>
      <Button v-if="can" id="full" @Click="toggle">{{ full ? text('Leave full screen', '退出全屏') : text('Full screen', '全屏') }}</Button>
      <Button id="logout" @Click="leave.submit()">{{ text('Log out', '退出登录') }}</Button>
    </form>
  </div>
</template>

<style scoped>
.edge { position: fixed; top: 0; left: 50%; transform: translate(-50%, calc(-100% + 5px)); padding-bottom: 5px; transition: transform .15s }
.edge:hover, .edge:focus-within { transform: none; translate: -50% 0 }
.bar { display: flex; gap: 6px; padding: 6px; border-radius: 0 0 8px 8px; background: #2c2c2c; box-shadow: 0 8px 16px rgba(0, 0, 0, .26) }
@media (prefers-reduced-motion: reduce) { .edge { transition: none } }
</style>
