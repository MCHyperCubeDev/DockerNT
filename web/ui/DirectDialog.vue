<script setup>
// Whether this browser and the server reach each other with UDP (direct.js): looks as soon as it is opened.
import {computed, ref, shallowRef} from 'vue';
import {ContentDialog, InfoBar, ProgressRing, TextBlock} from 'winuionweb';
import {rows, said, test} from './direct.js';
const {webntText: text} = window;
const dialog = ref(), found = shallowRef(null), failed = ref(false), looks = ref(false);
const good = computed(() => found.value?.way?.came || found.value?.relay === 'yes');
let ends = null;
async function look() {
  const mine = ends = new AbortController();
  found.value = null;
  failed.value = false;
  looks.value = true;
  const result = await test(mine.signal).catch(() => null);
  if (ends !== mine) return;  // closed, and perhaps opened again
  found.value = result;
  failed.value = !result;
  looks.value = false;
}
function open() {
  dialog.value.ShowAsync();
  look();
}
function again(sender, args) {
  args.Cancel = true;  // it stays open
  look();
}
function closed() {
  ends?.abort();
  ends = null;
}
defineExpose({open});
</script>

<template>
  <ContentDialog ref="dialog" :Title="text('Direct connection test', '检测 UDP 能否连通')" :PrimaryButtonText="text('Test again', '重新检测')" :IsPrimaryButtonEnabled="!looks"
                 :CloseButtonText="text('Close', '关闭')" DefaultButton="Close" @PrimaryButtonClick="again" @Closed="closed">
    <div id="direct-found" :data-result="found && JSON.stringify(found)">
      <div v-if="looks" class="looks">
        <ProgressRing :IsActive="true" />
        <TextBlock TextWrapping="Wrap" :Text="text('Finds out whether this device and the server can reach each other with UDP. Both ask a public server (Cloudflare, Google) for their address on the Internet. It takes about 20 seconds.',
                                                   '正在检测这台设备和服务器能不能用 UDP 直接连通，大约需要 20 秒。两边都会向公共服务器（Cloudflare、Google）询问自己的公网地址。')" />
      </div>
      <InfoBar v-if="failed" :IsOpen="true" :IsClosable="false" Severity="Error" :Message="text('The server does not answer.', '服务器没有响应。')" />
      <template v-if="found">
        <InfoBar id="direct-said" :IsOpen="true" :IsClosable="false" :Severity="good ? 'Success' : 'Warning'" :Message="said(found)" />
        <div v-for="[what, is] in rows(found)" :key="what" class="row">
          <TextBlock TextWrapping="Wrap" :Text="what" Foreground="{ThemeResource TextFillColorSecondaryBrush}" />
          <TextBlock TextWrapping="Wrap" :Text="is" />
        </div>
      </template>
    </div>
  </ContentDialog>
</template>

<style scoped>
/* Only where things are: how they look is the library's. */
#direct-found, #direct-found :deep(*) { box-sizing: border-box }
#direct-found { display: grid; gap: 12px }
.looks { display: grid; grid-template-columns: auto 1fr; align-items: center; gap: 16px }
.row { display: grid; grid-template-columns: 3fr 2fr; gap: 12px }
</style>
