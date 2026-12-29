<script>
const {webntText: text, webntChinese: chinese} = window;
const PAGES = [
  {Tag: 'display', Content: text('Display & connection', '显示与连接'), Icon: '\uE7F4'},
  {Tag: 'system', Content: text('Time & restart', '时间与重启'), Icon: '\uE917'},
  {Tag: 'access', Content: text('Access', '访问权限'), Icon: '\uE72E'},
  {Tag: 'about', Content: text('About', '关于'), Icon: '\uE946'},
];
const WHY = {
  public: text('While this is public, nothing can be set here.', '公共模式下不能在网页里修改设置。'),
  fixed: text('This was turned off where dockerNT is started.', '这一项已在启动 dockerNT 的地方关闭。'),
};
// The languages' own names for a time zone, as the browser has them.
function zone_name(zone) {
  const part = style => new Intl.DateTimeFormat(chinese ? 'zh-CN' : 'en', {timeZone: zone, timeZoneName: style}).formatToParts(new Date()).find(p => p.type === 'timeZoneName').value;
  try {
    const east = part('longOffset').replace('GMT', 'UTC'), city = zone.split('/').pop().replaceAll('_', ' ');
    return `${east === 'UTC' ? 'UTC+00:00' : east}  ${zone === 'Etc/UTC' ? text('Coordinated Universal Time', '协调世界时') : `${part('longGeneric')} (${city})`}`;
  } catch {
    return zone;
  }
}
</script>

<script setup>
// What can be set, for this browser and for the server: web/desktop/settings.py has the other side. The layout is WinUIonWeb's
// own for this: NavigationView with a page of SettingsCards.
import {computed, onMounted, ref, shallowRef} from 'vue';
import {AcrylicBrush, Border, Button, ComboBox, Expander, InfoBar, NavigationView, ProgressRing, ScrollViewer, SettingsCard, TextBlock, ToggleSwitch} from 'winuionweb';

const page = shallowRef(PAGES.find(p => p.Tag === location.hash.slice(1)) ?? PAGES[0]);
const state = shallowRef(null), error = ref(''), restarting = ref(false), restarted = ref(false), paper = ref(''), leave = ref();
const version = ref(0);  // the switches are made anew when the server has refused what they show
const zones = shallowRef([]);

// Where this was opened from. Only our own pages.
const from = new URLSearchParams(location.search).get('from') ?? '/';
const back = () => location.assign(/^\/(apps|app\/(start\/)?\w+)?(\?[\w=&.-]*)?$/.test(from) ? from : '/');

async function ask(what, options) {
  const answer = await fetch(`/settings/${what}`, {cache: 'no-store', headers: {'X-WebNT': '1'}, ...options});
  if (answer.status === 401) location.reload();
  if (!answer.ok) throw new Error(await answer.text() || `HTTP ${answer.status}`);
  return answer;
}
async function look() {
  try {
    state.value = await (await ask('state')).json();
    if (!zones.value.length) zones.value = [{id: '', name: text('As where dockerNT runs', '跟随运行环境')}, ...state.value.zones.map(id => ({id, name: zone_name(id)}))];
  } catch {
    if (!restarting.value) error.value = text('The server does not answer.', '服务器没有响应。');
  }
}
async function change(name, value) {
  if (state.value[name] === value) return;
  error.value = '';
  restarted.value = false;
  try {
    state.value = {...state.value, ...await (await ask('state', {method: 'POST', body: JSON.stringify({[name]: value})})).json()};
  } catch (e) {
    error.value = WHY[e.message] ?? text(`This could not be saved: ${e.message}`, `没有保存成功：${e.message}`);
    await look();
    ++version.value;
  }
}
async function restart() {
  const {began} = state.value;
  restarting.value = true;
  error.value = '';
  try {
    await ask('restart', {method: 'POST'});
    for (const until = Date.now() + 120000; state.value.began === began;) {
      if (Date.now() > until) throw new Error(text('Windows takes long to end. A program may be waiting for an answer on the desktop.', 'Windows 迟迟没有结束，可能有程序正在桌面上等你回答。'));
      await new Promise(r => setTimeout(r, 1000));
      await look();
    }
    restarted.value = true;
  } catch (e) {
    error.value = WHY[e.message] ?? e.message;
  }
  restarting.value = false;
}

const locked = computed(() => !state.value || state.value.public !== null);
const can = name => !locked.value && !state.value.fixed.includes(name);
const about = (name, what) => state.value?.fixed.includes(name) ? `${what} ${WHY.fixed}` : what;
const minutes = computed(() => Math.round(state.value.public / 6) / 10);

// Of this browser: web/desktop/desktop.js reads it.
const saving = ref(false);
try { saving.value = localStorage.getItem('dockernt-saving') === '1'; } catch { /* there is no storage */ }
function save_data(on) {
  saving.value = on;
  try { localStorage.setItem('dockernt-saving', on ? '1' : '0'); } catch { /* there is no storage */ }
}

function choose(item) {
  if (!item?.Tag) return;
  page.value = item;
  history.replaceState(null, '', `${location.search}#${item.Tag}`);
}
const go = path => location.assign(path);
onMounted(async () => {
  await look();
  const answer = await fetch('/settings/wallpaper').catch(() => null);
  if (answer?.ok) paper.value = '/settings/wallpaper';
});
const on = {OnContent: text('On', '开'), OffContent: text('Off', '关')};
</script>

<template>
  <div v-if="paper" id="wallpaper" :style="{backgroundImage: `url(${paper})`}" />
  <!-- Mica, as in Apps.vue. -->
  <Border id="mica">
    <Border.Background>
      <AcrylicBrush TintColor="#F3F3F3" :TintOpacity="0.5" :TintLuminosityOpacity="1" FallbackColor="#F3F3F3" />
    </Border.Background>
  </Border>
  <div id="settings">
    <NavigationView :MenuItemsSource="PAGES" :SelectedItem="page" :PaneTitle="text('dockerNT settings', 'dockerNT 设置')" :Header="page.Content" :OpenPaneLength="280"
                    :IsSettingsVisible="false" IsBackButtonVisible="Visible" :IsBackEnabled="true" @BackRequested="back" @SelectionChanged="(a, b) => choose((b ?? a)?.SelectedItem)">
      <ScrollViewer HorizontalScrollBarVisibility="Disabled" VerticalScrollBarVisibility="Auto">
        <div class="cards">
          <InfoBar v-if="error" id="error" :IsOpen="true" :IsClosable="false" Severity="Error" :Message="error" />
          <InfoBar v-if="state?.public != null && page.Tag !== 'about'" id="public" :IsOpen="true" :IsClosable="false" Severity="Informational" :Message="WHY.public" />
          <ProgressRing v-if="!state && !error" :IsActive="true" />

          <template v-if="state && page.Tag === 'display'">
            <TextBlock :Text="text('This browser', '这个浏览器')" Style="{ThemeResource BodyStrongTextBlockStyle}" />
            <SettingsCard :Header="text('Save mobile data', '移动数据优化')" HeaderIcon="&#xE8EA;"
                          :Description="text('Fewer and smaller pictures, for where data costs money', '减少画面数量和大小，适合按流量计费的网络')">
              <ToggleSwitch id="saving" :IsOn="saving" v-bind="on" @update:IsOn="save_data" />
            </SettingsCard>
            <TextBlock :Text="text('The server, for everybody who uses it', '服务器（对所有使用者生效）')" Style="{ThemeResource BodyStrongTextBlockStyle}" />
            <SettingsCard :key="`udp${version}`" :Header="text('Try UDP', '优先使用 UDP')" HeaderIcon="&#xE839;"
                          :Description="about('udp', text('Waits less where packets are lost. Goes over TCP where UDP does not get through. From the next time the desktop is opened.', '丢包时等待更少，连不通时自动改用 TCP。下次打开桌面时生效。'))">
              <ToggleSwitch id="udp" :IsOn="state.udp" :IsEnabled="can('udp')" v-bind="on" @update:IsOn="v => change('udp', v)" />
            </SettingsCard>
            <SettingsCard :Header="text('Look whether UDP gets through', '检测 UDP 能否连通')" HeaderIcon="&#xE9D9;" :IsClickEnabled="true" id="direct"
                          :Description="text('Between this device and the server, with the time it takes', '测试这台设备和服务器之间的直连和延迟')" @Click="go('/direct')" />
            <SettingsCard :key="`gpu${version}`" :Header="text('Draw with this device\'s graphics card', '用打开网页的设备的显卡绘制')" HeaderIcon="&#xE7F8;"
                          :Description="about('gpu', text('For programs such as Edge. Needs WebGPU in the browser. Open the desktop again and start the programs anew afterwards.', '用于 Edge 等程序，浏览器需要支持 WebGPU。修改后请重新打开桌面，并重新启动程序。'))">
              <ToggleSwitch id="gpu" :IsOn="state.gpu" :IsEnabled="can('gpu')" v-bind="on" @update:IsOn="v => change('gpu', v)" />
            </SettingsCard>
          </template>

          <template v-if="state && page.Tag === 'system'">
            <SettingsCard :key="`zone${version}`" :Header="text('Time zone', '时区')" HeaderIcon="&#xE774;" :Description="text('From the next start of Windows on', '重启 Windows 后生效')">
              <ComboBox id="zone" :ItemsSource="zones" DisplayMemberPath="name" SelectedValuePath="id" :SelectedValue="state.zone" :IsEnabled="!locked" Width="300" :MaxDropDownHeight="400"
                        @SelectionChanged="(a, b) => { const to = (b?.AddedItems ?? a?.AddedItems)?.[0]; if (to) change('zone', to.id); }" />
            </SettingsCard>
            <SettingsCard :Header="text('Restart Windows', '重启 Windows')" HeaderIcon="&#xE777;"
                          :Description="text('Programs that are open are closed. Save your work first.', '打开的程序会关闭，请先保存。')">
              <ProgressRing v-if="restarting" :IsActive="true" Width="20" Height="20" MinWidth="20" MinHeight="20" />
              <Button id="restart" :Style="state.restart ? 'AccentButtonStyle' : ''" :IsEnabled="!locked && !restarting" @Click="restart">{{ text('Restart', '重启') }}</Button>
            </SettingsCard>
            <InfoBar v-if="state.restart && !restarting" id="needed" :IsOpen="true" :IsClosable="false" Severity="Warning" :Message="text('The new time zone is there after a restart of Windows.', '新的时区要重启 Windows 后才生效。')" />
            <InfoBar v-if="restarted" id="restarted" :IsOpen="true" :IsClosable="false" Severity="Success" :Message="text('Windows has been restarted.', 'Windows 已重启。')" />
          </template>

          <template v-if="state && page.Tag === 'access'">
            <SettingsCard id="is-public" :Header="text('Public desktop', '公共模式')" HeaderIcon="&#xE716;"
                          :Description="text('Undoes what visitors have done when everybody has gone', '所有人离开后，自动还原访客的改动')">
              <TextBlock :Text="state.public == null ? on.OffContent : text(`On, after ${minutes} minutes`, `开，断开 ${minutes} 分钟后还原`)" />
            </SettingsCard>
            <SettingsCard id="asks" :Header="text('Password', '进入桌面的密码')" HeaderIcon="&#xE8D7;"
                          :Description="text('Whoever is in can use all of Windows, and its network', '能进入的人可以使用整个 Windows 和它的网络')">
              <TextBlock :Text="state.password ? text('Asked for', '需要') : text('Not asked for', '不需要')" />
            </SettingsCard>
            <Expander id="how" :Header="text('How to change these', '怎样修改这两项')" HeaderIcon="&#xE756;"
                      :Description="text('Only where dockerNT is started, not on this page', '只能在启动 dockerNT 的地方改，网页里改不了')">
              <div class="how">
                <TextBlock TextWrapping="Wrap" :Text="text('On a platform, set these environment variables and deploy again:', '部署在平台上：设置下面的环境变量，然后重新部署。')" />
                <TextBlock TextWrapping="Wrap" :Text="text('On your own computer, stop dockerNT, set them in a command prompt, and start it there:', '在自己电脑上：先停止 dockerNT，在命令行里设置后再从那里启动。')" />
                <pre>{{ text('DOCKERNT_PUBLIC=1            public\nDOCKERNT_PUBLIC_MINUTES=5    after how many minutes\nDOCKERNT_NO_PASSWORD=1       no password, only when public',
                              'DOCKERNT_PUBLIC=1            打开公共模式\nDOCKERNT_PUBLIC_MINUTES=5    断开几分钟后还原\nDOCKERNT_NO_PASSWORD=1       不要密码（只在公共模式有效）') }}</pre>
                <pre>Windows   set DOCKERNT_PUBLIC=1
          dockernt.cmd
Linux     DOCKERNT_PUBLIC=1 bash dockernt.sh</pre>
              </div>
            </Expander>
            <form ref="leave" method="post" action="/logout" @submit.prevent>
              <SettingsCard v-if="state.password" :Header="text('Log out', '退出登录')" :Description="text('In this browser', '只影响这个浏览器')" HeaderIcon="&#xF3B1;" :IsClickEnabled="true" :IsActionIconVisible="false" id="logout" @Click="leave.submit()" />
            </form>
          </template>

          <template v-if="state && page.Tag === 'about'">
            <SettingsCard Header="dockerNT" HeaderIcon="&#xE7F4;" :Description="text('Runs Windows programs on Linux, without a virtual machine', '不用虚拟机，在 Linux 上运行 Windows 程序')">
              <TextBlock id="made" :Text="state.made || text('from the repository', '从源代码运行')" />
            </SettingsCard>
            <SettingsCard :Header="text('Source and releases', '源代码和新版本')" HeaderIcon="&#xE8A7;" Description="github.com/MCHyperCubeDev/DockerNT" :IsClickEnabled="true" @Click="go('https://github.com/MCHyperCubeDev/DockerNT')" />
            <SettingsCard :Header="text('The look of these pages', '网页控件')" HeaderIcon="&#xE790;" Description="WinUIonWeb, github.com/Furry-Xiyi/WinUIonWeb" />
          </template>
        </div>
      </ScrollViewer>
    </NavigationView>
  </div>
</template>

<style scoped>
/* Only where things are: how they look is the library's. */
#wallpaper { position: fixed; inset: 0; background: center / cover }
#mica { position: fixed; inset: -1px }
#settings, #settings :deep(*) { box-sizing: border-box }  /* which the library counts on */
#settings { position: fixed; inset: 0 }
.cards { box-sizing: border-box; display: grid; gap: 4px; max-width: 1000px; padding: 16px 56px 40px }
.cards > :deep(.win-settings-card) { margin-bottom: 0 }
.cards > :deep(.win-text-block:not(:first-child)) { margin-top: 20px }
form { margin-top: 20px }
.how { display: grid; gap: 12px }
pre { margin: 0; font: 12px/18px Consolas, "Cascadia Mono", monospace; white-space: pre-wrap; overflow-wrap: anywhere }
@media (max-width: 640px) { .cards { padding: 12px 16px 32px } }
</style>
