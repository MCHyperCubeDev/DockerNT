<script>
const {webntText: text, webntChinese: chinese} = window;
const PAGES = [
  {Tag: 'display', Content: text('Display & connection', '显示与连接'), Icon: '\uE7F4'},
  {Tag: 'system', Content: text('Time & restart', '时间与重启'), Icon: '\uE917'},
  {Tag: 'access', Content: text('Access', '访问权限'), Icon: '\uE72E'},
  {Tag: 'about', Content: text('About', '关于'), Icon: '\uE946'},
];
const WHY = {
  password: text('That is not the password.', '密码不对。'),
  wait: text('Too many tries. Wait a few seconds.', '尝试次数太多，请等几秒再试。'),
  admin: text('The administrator\'s password needs 8 characters or more, and to be another than that of the desktop.', '管理密码至少 8 位，并且不能和桌面密码相同。'),
  links: text('The storage has no hard links, which a public desktop needs.', '这里的存储不支持硬链接，无法使用公共模式。'),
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
import {computed, onMounted, reactive, ref, shallowRef} from 'vue';
import {AcrylicBrush, Border, Button, ComboBox, InfoBar, NavigationView, NumberBox, PasswordBox, ProgressRing, ScrollViewer, SettingsCard, TextBlock, ToggleSwitch} from 'winuionweb';

const page = shallowRef(PAGES.find(p => p.Tag === location.hash.slice(1)) ?? PAGES[0]);
const state = shallowRef(null), error = ref(''), restarting = ref(false), restarted = ref(false), paper = ref(''), leave = ref();
const version = ref(0);  // the switches are made anew when the server has refused what they show
const zones = shallowRef([]);
const typed = ref(''), key = ref('');  // the password that who may come in is changed with: typed, and found to be right
const want = reactive({public: false, minutes: 5, open: false, admin: ''}), applied = ref(false);

// Where this was opened from. Only our own pages.
const from = new URLSearchParams(location.search).get('from') ?? '/';
const back = () => location.assign(/^\/(apps|app\/(start\/)?\w+)?(\?[\w=&.-]*)?$/.test(from) ? from : '/');

async function ask(what, body) {
  const answer = await fetch(`/settings/${what}`, {cache: 'no-store', headers: {'X-WebNT': '1'}, ...body && {method: 'POST', body: JSON.stringify({password: key.value, ...body})}});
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
    state.value = {...state.value, ...await (await ask('state', {set: {[name]: value}})).json()};
  } catch (e) {
    refused(e);
    await look();
    ++version.value;
  }
}
function refused(e) {
  if (e.message === 'password') key.value = '';
  error.value = WHY[e.message] ?? text(`This could not be done: ${e.message}`, `没有成功：${e.message}`);
}
async function unlock() {
  error.value = '';
  try {
    await ask('unlock', {password: typed.value});
    key.value = typed.value;
  } catch (e) {
    refused(e);
  }
  typed.value = '';
}
async function again(began, seconds) {
  for (const until = Date.now() + seconds * 1000; state.value.began === began;) {
    if (Date.now() > until) throw new Error(text('Windows takes long to end. A program may be waiting for an answer on the desktop.', 'Windows 迟迟没有结束，可能有程序正在桌面上等你回答。'));
    await new Promise(r => setTimeout(r, 1000));
    await look();
  }
}
async function restart() {
  const {began} = state.value;
  restarting.value = true;
  error.value = '';
  try {
    await ask('restart', {});
    await again(began, 120);
    restarted.value = true;
  } catch (e) {
    refused(e);
  }
  restarting.value = false;
}
function as_it_is() {
  Object.assign(want, {public: state.value.public, minutes: state.value.minutes, open: state.value.public && state.value.open, admin: ''});
}
async function apply() {
  const {began} = state.value, admin = want.admin;
  restarting.value = true;
  error.value = '';
  applied.value = false;
  try {
    const now = await (await ask('state', {set: {public: want.public, minutes: want.minutes, open: want.public && want.open, ...admin && {admin}}})).json();
    if (admin) key.value = admin;
    if (now.again) await again(began, 300);
    else state.value = now;
    as_it_is();
    applied.value = true;
  } catch (e) {
    refused(e);
  }
  restarting.value = false;
}

const locked = computed(() => !state.value || state.value.public && !key.value);
const needs_admin = computed(() => want.public && !want.open && !state.value.admin);
const changed = computed(() => want.admin || want.public !== state.value.public || want.public && (want.minutes !== state.value.minutes || want.open !== state.value.open));
const can = name => !locked.value && !state.value.fixed.includes(name);
const about = (name, what) => state.value?.fixed.includes(name) ? `${what} ${WHY.fixed}` : what;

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
  if (state.value) as_it_is();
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
          <InfoBar v-if="state && !state.key && page.Tag !== 'about'" id="shut" :IsOpen="true" :IsClosable="false" Severity="Warning"
                   :Message="text('Visitors know the password of the desktop, and there is none for the administrator yet. Start dockerNT with DOCKERNT_PUBLIC=0 once and set one here.', '访客也知道桌面密码，而管理密码还没有设置。请先用 DOCKERNT_PUBLIC=0 启动一次，再到这里设置。')" />
          <form v-else-if="state && !key && (page.Tag === 'access' || state.public && page.Tag !== 'about')" class="first" @submit.prevent="unlock">
            <SettingsCard id="unlock" :Header="state.key === 'own' ? text('The administrator\'s password', '管理密码') : text('The password of the desktop', '桌面密码')" HeaderIcon="&#xE72E;"
                          :Description="state.public ? text('While this is public, nothing is changed without it', '公共模式下，输入后才能修改设置') : text('Type it to change what is below', '输入后才能修改下面的选项')">
              <div class="row">
                <PasswordBox v-model:Password="typed" Width="200" />
                <Button Style="AccentButtonStyle" :IsEnabled="!!typed" @Click="unlock">{{ text('Unlock', '解锁') }}</Button>
              </div>
            </SettingsCard>
          </form>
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
            <SettingsCard :Header="text('Public desktop', '公共模式')" HeaderIcon="&#xE716;"
                          :Description="state.held ? WHY.fixed : text('Undoes what visitors have done when everybody has gone. It goes back to Windows as it is when this is turned on.', '所有人离开后，自动还原访客的改动。还原到打开公共模式那一刻的 Windows。')">
              <ToggleSwitch id="is-public" :IsOn="want.public" :IsEnabled="!!key && !state.held && !restarting" v-bind="on" @update:IsOn="v => want.public = v" />
            </SettingsCard>
            <SettingsCard :Header="text('Minutes until then', '断开几分钟后还原')" HeaderIcon="&#xE917;" :Description="text('Who comes back within them finds everything as it was', '在这段时间内回来，一切保持原样')">
              <NumberBox id="minutes" :Value="want.minutes" :Minimum="1" :Maximum="1440" SpinButtonPlacementMode="Inline" Width="140" :IsEnabled="!!key && want.public && !restarting"
                         @update:Value="v => want.minutes = Math.min(1440, Math.max(1, Math.round(v) || 5))" />
            </SettingsCard>
            <SettingsCard :Header="text('Ask visitors for the password', '访客需要输入桌面密码')" HeaderIcon="&#xE8D7;"
                          :Description="text('Can only be turned off for a public desktop. Whoever finds the address can then use Windows and its network.', '只有公共模式能关闭。关闭后，知道网址的人都能使用这个 Windows 和它的网络。')">
              <ToggleSwitch id="asks" :IsOn="!want.public || !want.open" :IsEnabled="!!key && want.public && !restarting" v-bind="on" @update:IsOn="v => want.open = !v" />
            </SettingsCard>
            <SettingsCard v-if="key" :Header="state.admin ? text('Another administrator\'s password', '更换管理密码') : text('A password for the administrator', '单独的管理密码')" HeaderIcon="&#xE8D7;"
                          :Description="needs_admin ? text('Needed here: visitors are given that of the desktop. 8 characters or more.', '必须设置，因为访客会知道桌面密码。至少 8 位。') : text('Only for this page, 8 characters or more. Leave it empty to keep it as it is.', '只用于修改设置，至少 8 位。留空则不变。')">
              <PasswordBox id="admin" v-model:Password="want.admin" Width="200" :IsEnabled="!restarting" />
            </SettingsCard>
            <SettingsCard v-if="key" :Header="text('Apply', '应用')" HeaderIcon="&#xE777;"
                          :Description="text('Windows restarts if who may come in changes: programs that are open are closed. When it was public, what visitors have done is undone.', '公共模式的改动会重启 Windows，打开的程序会关闭。如果之前是公共模式，访客的改动会被还原。')">
              <ProgressRing v-if="restarting" :IsActive="true" Width="20" Height="20" MinWidth="20" MinHeight="20" />
              <Button id="apply" Style="AccentButtonStyle" :IsEnabled="!!changed && !restarting && (!needs_admin || want.admin.length >= 8)" @Click="apply">{{ text('Apply', '应用') }}</Button>
            </SettingsCard>
            <InfoBar v-if="applied && !changed" id="applied" :IsOpen="true" :IsClosable="false" Severity="Success" :Message="text('Done.', '已生效。')" />
            <form ref="leave" method="post" action="/logout" @submit.prevent>
              <SettingsCard v-if="!state.open" :Header="text('Log out', '退出登录')" :Description="text('In this browser', '只影响这个浏览器')" HeaderIcon="&#xF3B1;" :IsClickEnabled="true" :IsActionIconVisible="false" id="logout" @Click="leave.submit()" />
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
.first { margin: 0 }
.row { display: flex; flex-wrap: wrap; gap: 8px }
@media (max-width: 640px) { .cards { padding: 12px 16px 32px } }
</style>
