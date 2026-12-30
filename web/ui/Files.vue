<script setup>
// The shared folder, in what the ball opens: what is in it, and what is on its way (files.js).
import {computed, onMounted, onUnmounted, ref, shallowRef, watch} from 'vue';
import {Button, FontIcon, ProgressBar, ProgressRing, StackPanel, TextBlock} from 'winuionweb';
import {amount, by_tcp, by_udp, changed, choose, forget, list, moving, send} from './files.js';
const {webntText: text, webntChinese: chinese} = window;
const emit = defineEmits(['back']);

const props = defineProps({shown: Boolean});
const path = defineModel('path', {type: String, default: ''});
const found = shallowRef(null), failed = ref(''), input = ref();
async function look() {
  const at = path.value;
  try {
    const now = await list(at);
    if (at === path.value) found.value = now, failed.value = '';
  } catch (error) {
    if (at !== path.value) return;
    if (error.message === '404' && at) return void (path.value = '');
    failed.value = error.message === '401' ? text('Log in again.', '请重新登录。') : text('The server does not answer.', '服务器没有响应。');
  }
}
let timer = 0;
onMounted(() => { look(); timer = setInterval(() => { if (props.shown && !document.hidden) look(); }, 3000); });
onUnmounted(() => clearInterval(timer));
watch(changed, look);
watch(() => props.shown, shown => { if (shown) look(); });
watch(path, () => { found.value = null; look(); });

const below = name => path.value ? `${path.value}/${name}` : name;
const up = () => path.value ? (path.value = path.value.split('/').slice(0, -1).join('/')) : emit('back');
const title = computed(() => path.value.split('/').pop() || text('Shared folder', '共享文件夹'));

// How files come: kept in this browser.
const can_udp = ref(window.webntWays.input.able && !!globalThis.RTCPeerConnection), udp = ref(false);
const way = () => { can_udp.value = window.webntWays.input.able && !!globalThis.RTCPeerConnection; };
addEventListener('webnt-line', way);
onUnmounted(() => removeEventListener('webnt-line', way));
try { udp.value = localStorage.getItem('dockernt-files') === 'udp'; } catch { /* there is no storage */ }
function turn(on) {
  udp.value = on;
  try { localStorage.setItem('dockernt-files', on ? 'udp' : 'tcp'); } catch { /* there is no storage */ }
}
function open(item) {
  if (item.folder) return void (path.value = below(item.name));
  udp.value && can_udp.value ? by_udp(below(item.name), item.name, item.size) : by_tcp(below(item.name), item.name);
}
const when = new Intl.DateTimeFormat(chinese ? 'zh-CN' : undefined, {month: 'numeric', day: 'numeric', hour: '2-digit', minute: '2-digit'});
const about = item => (item.folder ? '' : `${amount(item.size)} · `) + when.format(item.time * 1000);
const how_far = one => one.said || `${amount(one.done)} / ${amount(one.size)}${one.rate ? ` · ${amount(one.rate)}/s` : ''}`;
</script>

<template>
  <StackPanel id="files" :Spacing="12">
    <div class="head">
      <Button id="files-back" Padding="0" Width="32" Height="32" MinWidth="32" :aria-label="text('Back', '返回')" :title="text('Back', '返回')" @Click="up"><FontIcon Glyph="&#xE72B;" FontSize="14" /></Button>
      <TextBlock :Text="title" Style="{ThemeResource BodyStrongTextBlockStyle}" TextTrimming="CharacterEllipsis" />
    </div>
    <TextBlock :Text="text('This is the Downloads folder in Windows: what is dragged there can be taken from here.', '就是 Windows 里的“下载”（Downloads）文件夹，拖进去的文件可以在这里下载。')"
               Style="{ThemeResource CaptionTextBlockStyle}" Foreground="{ThemeResource TextFillColorSecondaryBrush}" TextWrapping="Wrap" />
    <div class="does">
      <Button id="upload" Style="{ThemeResource AccentButtonStyle}" @Click="choose(input)">{{ text('Upload files', '上传文件') }}</Button>
      <DropDownButton v-if="can_udp" id="files-way" :Content="text('Download: ', '下载线路：') + (udp ? 'UDP' : 'TCP')">
        <DropDownButton.Flyout>
          <MenuFlyout Placement="BottomEdgeAlignedLeft">
            <RadioMenuFlyoutItem v-for="[on, name] in [[false, 'TCP'], [true, text('UDP (TCP if there is no way)', 'UDP（连不通时用 TCP）')]]"
                                 :key="name" GroupName="files-way" :IsChecked="on === udp" :Text="name" @Click="turn(on)" />
          </MenuFlyout>
        </DropDownButton.Flyout>
      </DropDownButton>
      <input ref="input" type="file" multiple hidden @change="send([...input.files], path)">
    </div>
    <div v-if="moving.length" id="moving">
      <div v-for="one in moving" :key="one.id" class="moving" :data-ended="one.ended" :data-failed="one.failed">
        <FontIcon :Glyph="one.up ? '\uE898' : '\uE896'" FontSize="16" />
        <div class="what">
          <TextBlock :Text="one.name" TextTrimming="CharacterEllipsis" />
          <ProgressBar v-if="!one.ended" :Value="one.size ? one.done / one.size * 100 : 0" :Maximum="100" />
          <TextBlock :Text="how_far(one)" Style="{ThemeResource CaptionTextBlockStyle}" :Foreground="`{ThemeResource ${one.failed ? 'SystemFillColorCriticalBrush' : 'TextFillColorSecondaryBrush'}}`" TextWrapping="Wrap" />
        </div>
        <Button Padding="0" Width="32" Height="32" MinWidth="32" :aria-label="one.ended ? text('Remove from the list', '从列表移除') : text('Cancel', '取消')" @Click="one.stop ? one.stop() : forget(one)"><FontIcon Glyph="&#xE711;" FontSize="12" /></Button>
      </div>
    </div>
    <TextBlock v-if="failed" :Text="failed" TextWrapping="Wrap" />
    <div v-else-if="!found" class="wait"><ProgressRing :IsActive="true" Width="20" Height="20" MinWidth="20" MinHeight="20" /></div>
    <TextBlock v-else-if="!found.items.length" id="files-none" :Text="text('Nothing is in it yet.', '文件夹是空的。')" Foreground="{ThemeResource TextFillColorSecondaryBrush}" />
    <div v-else id="files-list">
      <button v-for="item in found.items" :key="item.name" type="button" :title="item.name" @click="open(item)" @mousedown.prevent>
        <FontIcon :Glyph="item.folder ? '\uE8B7' : '\uE8A5'" FontSize="16" />
        <span class="what">
          <TextBlock :Text="item.name" TextTrimming="CharacterEllipsis" />
          <TextBlock :Text="about(item)" Style="{ThemeResource CaptionTextBlockStyle}" Foreground="{ThemeResource TextFillColorSecondaryBrush}" />
        </span>
        <FontIcon :Glyph="item.folder ? '\uE76C' : '\uE896'" FontSize="12" />
      </button>
    </div>
    <TextBlock v-if="found" :Text="(found.more ? text('Not all are shown. ', '文件太多，没有全部显示。') : '') + text(`${amount(found.free)} free`, `服务器剩余空间 ${amount(found.free)}`)"
               Style="{ThemeResource CaptionTextBlockStyle}" Foreground="{ThemeResource TextFillColorSecondaryBrush}" />
  </StackPanel>
</template>

<style scoped>
/* Only where things are: how they look is the library's. */
#files, #files :deep(*) { box-sizing: border-box }
.head { display: grid; grid-template-columns: auto 1fr; align-items: center; gap: 8px }
.does { display: flex; flex-wrap: wrap; gap: 8px }
.what { display: grid; gap: 2px; min-width: 0 }
#moving { display: grid; gap: 8px; max-height: 180px; overflow-y: auto; scrollbar-width: thin }
.moving { display: grid; grid-template-columns: 16px minmax(0, 1fr) 32px; align-items: center; gap: 12px }
#files-list { display: grid; max-height: min(320px, 40vh); overflow-y: auto; scrollbar-width: thin; margin: 0 -8px }
#files-list button { display: grid; grid-template-columns: 16px minmax(0, 1fr) 12px; align-items: center; gap: 12px; padding: 6px 8px; border: 0; border-radius: 4px; background: none; color: inherit; font: inherit; text-align: left; cursor: pointer }
#files-list button:hover { background: var(--SubtleFillColorSecondaryBrush) }
#files-list button:focus-visible { outline: 2px solid var(--FocusStrokeColorOuterBrush, #fff); outline-offset: -2px }
.wait { display: grid; place-items: center; padding: 12px }
</style>
