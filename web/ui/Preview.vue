<script>
const text = window.webntText, shell = window.webntShell;
const kWidth = 208, kHeight = 124;
// Asks Windows for a picture. Of a window that is minimized it has what that looked like before.
export const ask = id => shell.send(`O ${id} ${Math.min(999, Math.round(kWidth * devicePixelRatio))} ${Math.min(999, Math.round(kHeight * devicePixelRatio))}`);
const known = new Map();  // by window: the last picture that Windows sent, for when it is minimized
addEventListener('webnt-shell', ({detail: {picture, windows}}) => {
  if (picture?.[1]) known.set(...picture);
  if (windows) for (const id of known.keys()) if (!windows.some(w => w[0] === id)) known.delete(id);
});
</script>

<script setup>
// A window's picture over the taskbar. The page has seen most windows and shows that at once; what it cannot know, because
// something is in front of the window, it asks Windows for.
import {onBeforeUnmount, onMounted, ref} from 'vue';
import {Button, FontIcon} from 'winuionweb';

const {window: mine} = defineProps({window: {type: Object, required: true}});
defineEmits(['choose', 'shut']);
const sheet = ref(), empty = ref(true);

function draw(picture, width, height) {
  if (!sheet.value || !width || !height) return;
  const k = Math.min(kWidth / width, kHeight / height, 1), c = sheet.value, sharp = devicePixelRatio;
  c.width = Math.max(1, Math.round(width * k * sharp));
  c.height = Math.max(1, Math.round(height * k * sharp));
  c.style.width = c.width / sharp + 'px';
  c.style.height = c.height / sharp + 'px';
  const paint = c.getContext('2d');
  paint.imageSmoothingQuality = 'high';
  paint.drawImage(picture, 0, 0, c.width, c.height);
  empty.value = false;
}
async function sent(address) {
  const image = new Image();
  image.src = address;
  await image.decode().catch(() => {});
  draw(image, image.naturalWidth, image.naturalHeight);
}
const told = ({detail: {picture}}) => { if (picture?.[0] === mine.id && picture[1]) sent(picture[1]); };
function look() {
  const seen = shell.picture(mine.id);
  if (seen) draw(seen, seen.width, seen.height);
  else if (known.has(mine.id)) sent(known.get(mine.id));
  // What is minimized does not change: its picture is asked for until there is one.
  if (mine.minimized ? !seen && !known.has(mine.id) : !shell.drawn_here(mine.id)) ask(mine.id);
}
let timer = 0;
onMounted(() => {
  addEventListener('webnt-shell', told);
  look();
  timer = setInterval(look, 2000);
});
onBeforeUnmount(() => {
  removeEventListener('webnt-shell', told);
  clearInterval(timer);
});
</script>

<template>
  <div class="preview" role="button" tabindex="0" :aria-label="mine.title" @click="$emit('choose')" @keydown.enter.self="$emit('choose')">
    <div class="head">
      <img v-if="mine.icon" :src="mine.icon" alt="">
      <span>{{ mine.title }}</span>
      <span class="shut" @click.stop><Button Style="SubtleButtonStyle" Width="28" Height="28" Padding="0" :aria-label="text(`Close ${mine.title}`, `关闭 ${mine.title}`)" @Click="$emit('shut')"><FontIcon :Glyph="'\uE8BB'" FontSize="10" /></Button></span>
    </div>
    <div class="picture">
      <canvas v-show="!empty" ref="sheet" />
      <img v-if="empty && mine.icon" :src="mine.icon" alt="">
    </div>
  </div>
</template>

<style scoped>
.preview { flex: none; box-sizing: border-box; width: 224px; padding: 4px 8px 8px; border-radius: var(--ControlCornerRadius, 4px); color: var(--TextFillColorPrimaryBrush); font: 12px/16px var(--ContentControlThemeFontFamily); outline: none; user-select: none; -webkit-user-select: none }
.preview:hover { background: var(--SubtleFillColorSecondaryBrush) }
.preview:active { background: var(--SubtleFillColorTertiaryBrush) }
.preview:focus-visible { outline: 2px solid var(--SystemControlFocusVisualPrimaryBrush); outline-offset: -2px }
.head { display: flex; align-items: center; gap: 8px; height: 32px }
.head img { width: 16px; height: 16px }
.head .shut { flex: none }
.head span:not(.shut) { flex: 1; min-width: 0; overflow: hidden; text-overflow: ellipsis; white-space: nowrap }
.picture { display: grid; place-items: center; height: 124px }
.picture canvas { border-radius: 4px }
.picture img { width: 48px; height: 48px }
</style>
