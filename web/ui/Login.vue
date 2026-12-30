<script setup>
// `text` is from /text.js.
import {nextTick, onMounted, ref} from 'vue';
import {Button, InfoBar, PasswordBox} from 'winuionweb';

const password = ref(''), box = ref(), form = ref(), to = location.pathname + location.search, wrong = location.hash === '#wrong';
async function go() {
  await nextTick();
  if (password.value) form.value.submit();
}
onMounted(() => box.value.Focus());
</script>

<template>
  <main class="page">
    <form ref="form" class="narrow" method="post" action="/login" @submit.prevent="go">
      <h1>dockerNT</h1>
      <InfoBar v-if="wrong" :IsOpen="true" :IsClosable="false" Severity="Error" :Message="text('That is not the password.', '密码不对。')" />
      <PasswordBox ref="box" v-model:Password="password" :Header="text('Password', '密码')" HorizontalAlignment="Stretch"
                   @KeyDown="e => e.key === 'Enter' && go()" />
      <p class="soft small">{{ text('It is shown in the window that started dockerNT. On a platform it is what you set there as DOCKERNT_PASSWORD, or in the log. DOCKERNT_ADMIN_PASSWORD, if there is one, will do, too.', '密码显示在启动 dockerNT 的窗口里。部署在平台上时，是你设置的 DOCKERNT_PASSWORD；没有设置就在日志里。也可以用管理密码 DOCKERNT_ADMIN_PASSWORD。') }}</p>
      <input type="hidden" name="password" :value="password">
      <input type="hidden" name="to" :value="to">
      <Button Style="AccentButtonStyle" HorizontalAlignment="Stretch" :IsEnabled="!!password" @Click="go">{{ text('Go on', '进入') }}</Button>
    </form>
  </main>
</template>

<script>
const text = window.webntText;
</script>

<style scoped>
form { display: grid; gap: 12px }
h1 { margin-bottom: 8px }
</style>
