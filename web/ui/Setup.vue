<script>
const {webntText: text, webntChinese: chinese} = window;
const SIZES = {'en-US': 6.2, 'zh-CN': 6.3};  // GB
const NAMES = {
  permission: text('Ask Windows for permission', '请求 Windows 授权'),
  copy: text('Copy the system files', '复制系统文件'),
  download: text('Download from Microsoft', '从微软下载'),
  upload: text('Read the image', '读取镜像文件'),
  install: text('Install Windows', '安装 Windows'),
  start: text('Start the desktop', '启动桌面'),
  add: text('Add what 32-bit programs need', '补装 32 位程序需要的文件'),
};
const STEPS = {local: ['permission', 'copy', 'start'], download: ['download', 'install', 'start'], image: ['upload', 'install', 'start']};
const OTHER = text('It is not the same Windows as the installed one. Choose another source, or install Windows anew.',
                   '这个来源和已安装的 Windows 不是同一个版本。请换一个来源，或改为重新安装。');
const NOTES = {
  permission: text('Look for a question of Windows, and choose Yes. It may be behind this window.', '请在 Windows 弹出的提示中选择“是”。提示可能被这个窗口挡住。'),
  download: text('You can close this page and come back.', '可以关闭这个页面，稍后再回来。'),
  upload: text('Leave this page open until the file is read.', '文件读取完之前请不要关闭页面。'),
};
const ERRORS = {
  permission: text('Without the permission the registry cannot be read. Try again, or download Windows.', '没有获得授权，无法读取注册表。可以重试，或改为下载。'),
  upload: text('The file did not arrive whole. Choose it again.', '文件没有传完，请重新选择。'),
  // What pntsetup says.
  'The installed Windows is another one than the image has.': OTHER,
  "This computer's Windows was updated since, or the installed one is from elsewhere. Install it anew.": OTHER,
};
// What pocketnt --check looks at: kernel/src/selfcheck.cpp.
const CHECKS = {
  'system-calls': text('Catching system calls (seccomp)', '拦截系统调用（seccomp）'),
  'thread-register': text('The register for thread data (gs)', '线程数据寄存器（gs）'),
  faults: text('Memory faults', '内存访问异常'),
  'write-faults': text('Telling writes from reads in memory faults', '区分内存异常是读还是写'),
  addresses: text('Fixed and large memory areas', '固定地址和大块内存地址'),
  files: text('Running programs from the data folder', '在数据文件夹里运行程序'),
  processes: text('Memory shared between processes', '进程之间共享内存'),
  sockets: text('Local sockets', '本地套接字'),
  threads: text('A thousand threads', '一千个线程'),
  kernel: text('Starting the kernel', '启动内核'),
};
</script>

<script setup>
// Asks where Windows comes from and shows how far it is: web/desktop/setup.py has the other side.
import {computed, onMounted, ref, shallowRef} from 'vue';
import {Button, ComboBox, InfoBar, ProgressBar, ProgressRing, RadioButton, SymbolIcon} from 'winuionweb';

const state = shallowRef(null), phase = ref(''), error = ref(''), source = ref(''), sending = ref(false);
const language = ref(chinese ? 'zh-CN' : 'en-US'), file = shallowRef(null), picker = ref(), leave = ref();
// A Windows from before 1.1 has no part for 32-bit programs. Only that is asked for then, unless one chooses to install all of it again.
const anew = ref(false), adds = computed(() => !!state.value?.adds && !anew.value);
const languages = shallowRef([]);  // set once: with another array the ComboBox forgets what is selected
const choosing = computed(() => phase.value === 'choose' && !sending.value);
const found = is => (state.value?.check ?? []).filter(c => c[0] === is).map(([, name, why]) => `${CHECKS[name] ?? name}${why ? text(': ', '：') + why : ''}`);
const missing = computed(() => found('missing')), limited = computed(() => found('limited'));
const ready = computed(() => !missing.value.length && source.value && (source.value !== 'image' || file.value));

const sources = computed(() => [
  ...(state.value?.local ? [{id: 'local', name: text("Take this computer's Windows", '提取本机的 Windows'), size: text('No download', '不用下载'),
    about: adds.value ? text('Its files are only read. It has to be the Windows dockerNT was installed from, without an update since.', '只读取系统文件，不改动本机。需要是当初提取的那个 Windows，并且之后没有更新过。')
      : text("Its system files are only read. Windows asks once for an administrator's permission, to write a copy of its registry.",
                '只读取系统文件，不改动本机。Windows 会请求一次管理员权限，用来导出注册表副本。')}] : []),
  {id: 'download', name: text('Download from Microsoft', '从微软下载'), size: `${SIZES[language.value]} GB`,
   about: text("Windows 11 Pro 26H2, Microsoft's own file, checked when it is here. A download that broke off goes on where it stopped.",
               'Windows 11 专业版 26H2，微软官方文件，下载后校验。中断后可以接着下载。')},
  {id: 'image', name: text('Choose an ISO or ESD file', '选择 ISO 或 ESD 文件'), size: file.value ? `${(file.value.size / 1e9).toFixed(1)} GB` : '',
   about: text('An installation image of Windows 11 for x64 you already have, with the Pro edition in it.', '你已经下载好的 Windows 11 x64 安装镜像，需要包含专业版。')},
]);

const room = computed(() => adds.value ? state.value.needs_x86 : state.value.needs);
const step = computed(() => sending.value && phase.value === 'choose' ? STEPS[source.value][0] : phase.value === 'working' ? state.value.step : 'start');
const why = computed(() => {
  if (error.value !== 'space') return ERRORS[error.value] ?? error.value;
  const {free} = state.value, needs = room.value, gb = n => (n / 1e9).toFixed(1);
  const needed = gb(needs[source.value] + (source.value === 'image' ? file.value?.size ?? 0 : 0));
  return text(`There is not enough space where dockerNT keeps its files: ${needed} GB are needed, ${gb(free)} GB are free.`,
              `dockerNT 存放文件的磁盘空间不足：需要 ${needed} GB，只剩 ${gb(free)} GB。`);
});
const steps = computed(() => {
  const all = STEPS[source.value || {permission: 'local', copy: 'local', upload: 'image'}[step.value] || 'download'];
  const list = adds.value ? all.filter(name => name !== 'permission') : all;
  return list.map((name, i) => ({name, is: Math.sign(i - list.indexOf(step.value))}));  // -1 done, 0 now, 1 to come
});
const told = computed(() => {
  const {done = 0, total = 0} = state.value ?? {};
  if (step.value === 'start' || !total) return '';
  if (done >= total && step.value === 'download') return text('checking', '正在校验');
  return `${(done / 1e9).toFixed(1)} / ${(total / 1e9).toFixed(1)} GB`;
});

const headers = {'X-WebNT': '1'};  // setup.py wants it
let broken = false;  // a request ended without an answer
async function look() {
  try {
    const answer = await fetch('/state', {cache: 'no-store'});
    if (answer.status === 401) return location.reload();
    const now = await answer.json();
    if (now.phase === 'desktop') return location.reload();  // this page's address shows it now
    if (!source.value && now.phase === 'choose') source.value = now.setup.local ? 'local' : 'download';
    if (now.phase === 'choose' && phase.value !== 'choose') error.value = now.setup.error || (broken ? 'upload' : '');
    broken = false;
    if (!languages.value.length) languages.value = Object.entries(now.setup.languages).map(([id, name]) => ({id, name}));
    state.value = now.setup;
    if (now.phase === 'working') anew.value = now.setup.anew;
    phase.value = now.phase;
  } catch {
    // Between the end of the setup and the start of the desktop nobody answers.
  }
  setTimeout(look, 700);
}

async function install() {
  if (!ready.value || sending.value) return;
  error.value = '';
  if (source.value === 'image' && state.value.free < room.value.image + file.value.size) {
    error.value = 'space';
    return;
  }
  sending.value = true;
  try {
    const answer = source.value === 'image'
      ? await fetch(state.value.adds && anew.value ? '/image?anew' : '/image', {method: 'POST', headers, body: file.value})
      : await fetch('/install', {method: 'POST', headers, body: JSON.stringify({source: source.value, language: language.value, anew: anew.value})});
    if (answer.ok) phase.value = 'working', state.value = {...state.value, step: source.value === 'image' ? 'install' : source.value === 'local' && adds.value ? 'copy' : STEPS[source.value][0], done: 0, total: 0};
    else phase.value = 'choose', error.value = await answer.text() || `HTTP ${answer.status}`;
  } catch {
    phase.value = '';  // what became of it comes with the state
    broken = true;
  }
  sending.value = false;
}
onMounted(look);
</script>

<template>
  <main class="page">
    <section v-if="choosing" id="choose">
      <h1>{{ adds ? text('Add support for 32-bit programs', '补装 32 位程序支持') : text('Where should Windows come from?', 'Windows 系统文件从哪里来？') }}</h1>
      <p v-if="adds" class="soft">{{ text('This version runs 32-bit programs, too. The installed Windows lacks their files: add them once, and the desktop starts. Your programs and files stay.',
                                          '新版本可以运行 32 位程序，但已安装的 Windows 缺少相应的文件。补装一次后就会进入桌面，你的程序和文件都会保留。') }}</p>
      <p v-else class="soft">{{ text("You choose this once. dockerNT itself has none of Microsoft's files.", '只需要选一次。dockerNT 自己不带微软的文件。') }}</p>
      <div v-if="state.check?.length" id="check">
        <InfoBar v-if="missing.length" :IsOpen="true" :IsClosable="false" Severity="Error" :Title="text('Windows programs cannot run here.', '这里运行不了 Windows 程序。')"
                 :Message="text('This system does not allow: ', '这个系统不允许：') + missing.join(text('; ', '；'))" />
        <InfoBar v-else-if="limited.length" :IsOpen="true" :IsClosable="false" Severity="Warning" :Title="text('This system can run it, with limits.', '自检通过，但有限制。')"
                 :Message="limited.join(text('; ', '；'))" />
        <InfoBar v-else :IsOpen="true" :IsClosable="false" Severity="Success" :Title="text('This system can run Windows programs.', '自检通过，这里可以运行 Windows 程序。')" />
      </div>
      <div v-if="state.adds && anew" id="loss"><InfoBar :IsOpen="true" :IsClosable="false" Severity="Warning" :Title="text('The installed Windows and all files in it will be deleted.', '已安装的 Windows 和其中的所有文件会被删除。')" /></div>
      <div v-if="error" id="error"><InfoBar :IsOpen="true" :IsClosable="false" Severity="Error"
               :Title="ERRORS[error] || error === 'space' ? '' : text('That did not work.', '安装没有成功。')" :Message="why" /></div>
      <div class="sources" role="radiogroup">
        <div v-for="s in sources" :key="s.id" class="source" :class="{chosen: source === s.id}" :data-source="s.id" @click="source = s.id">
          <RadioButton GroupName="source" :IsChecked="source === s.id" :Content="s.name" @Checked="source = s.id" />
          <span class="soft">{{ s.size }}</span>
          <p class="soft small">{{ s.about }}</p>
          <div v-if="source === s.id && s.id === 'download' && !adds" class="more">
            <ComboBox :Header="text('Language', '语言')" :ItemsSource="languages" DisplayMemberPath="name" SelectedValuePath="id" :SelectedValue="language"
                      MinWidth="180" @SelectionChanged="(_, e) => { const to = (e?.AddedItems ?? _?.AddedItems)?.[0]; if (to) language = to.id; }" />
          </div>
          <div v-if="source === s.id && s.id === 'image'" class="more file">
            <Button @Click="picker.click()">{{ text('Choose a file…', '选择文件…') }}</Button>
            <span>{{ file?.name }}</span>
          </div>
        </div>
      </div>
      <input ref="picker" type="file" accept=".iso,.esd,.wim" hidden @change="file = picker.files[0]">
      <footer>
        <p class="soft small">{{ text("You need a license for Windows 11. By going on you accept Microsoft's license terms.", '需要有 Windows 11 许可证。继续即表示接受微软的许可条款。') }}</p>
        <form ref="leave" method="post" action="/logout" @submit.prevent><Button id="logout" @Click="leave.submit()">{{ text('Log out', '退出登录') }}</Button></form>
        <Button v-if="state.adds" id="anew" @Click="anew = !anew">{{ anew ? text('Back', '返回补装') : text('Install anew…', '改为重新安装…') }}</Button>
        <Button id="install" Style="AccentButtonStyle" MinWidth="120" :IsEnabled="!!ready" @Click="install">{{ adds ? text('Add', '开始补装') : text('Install', '开始安装') }}</Button>
      </footer>
    </section>
    <section v-else-if="phase || sending" id="work">
      <h1>{{ step === 'start' ? text('Almost there', '马上就好') : adds ? text('Adding support for 32-bit programs', '正在补装 32 位程序支持') : text('Setting up Windows', '正在准备 Windows') }}</h1>
      <p class="soft note">{{ NOTES[step] }}</p>
      <ol>
        <li v-for="s in steps" :key="s.name" :class="{soft: s.is > 0}">
          <ProgressRing v-if="s.is === 0" :IsActive="true" Width="16" Height="16" MinWidth="16" MinHeight="16" />
          <SymbolIcon v-else-if="s.is < 0" Symbol="Accept" />
          <i v-else />
          <span>{{ NAMES[adds && s.name === 'install' ? 'add' : s.name] }}</span>
          <span v-if="s.is === 0" class="soft">{{ told }}</span>
          <ProgressBar v-if="s.is === 0 && told" class="bar" :Maximum="state.total" :Value="state.done" HorizontalAlignment="Stretch" />
        </li>
      </ol>
    </section>
  </main>
</template>

<style scoped>
h1 + p { margin-top: 4px }
#error, #check, #loss { margin-top: 20px }
.sources { display: grid; gap: 4px; margin: 24px 0 }
/* As a card of WinUI's settings pages. */
.source { display: grid; grid-template-columns: 1fr auto; align-items: center; gap: 0 16px; padding: 12px 16px 14px; cursor: pointer;
          border: 1px solid rgba(0, 0, 0, .1); border-radius: 4px; background: rgba(255, 255, 255, .051) }
.source:hover { background: rgba(255, 255, 255, .084) }
.source.chosen { border-color: var(--AccentFillColorDefaultBrush, #60cdff) }
.source > .small, .more { grid-column: 1 / -1; padding-left: 28px }
.more { padding-top: 12px }
.file { display: flex; align-items: center; gap: 12px }
.file span { min-width: 0; overflow: hidden; text-overflow: ellipsis; white-space: nowrap }
footer { display: flex; align-items: center; justify-content: space-between; gap: 12px }
footer > p { flex: 1; margin-right: 12px }
footer > :not(p) { flex: none }
@media (max-width: 600px) {
  footer { flex-wrap: wrap; justify-content: flex-end }
  footer > p { flex-basis: 100%; margin: 0 0 4px }
}
.note { min-height: 20px }
ol { list-style: none; margin: 28px 0 0; padding: 0; display: grid; gap: 4px }
li { display: grid; grid-template-columns: 20px 1fr auto; align-items: center; gap: 10px 12px; padding: 14px 16px; border-radius: 4px;
     background: rgba(255, 255, 255, .051) }
li span { font-variant-numeric: tabular-nums }
.bar { grid-column: 2 / -1 }
i { width: 6px; height: 6px; margin-left: 5px; border-radius: 50%; background: currentColor; opacity: .5 }
</style>
