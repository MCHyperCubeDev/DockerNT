// Asks where Windows comes from and shows how far it is: setup.py has the other side.
'use strict';

const form = document.getElementById('choose'), work = document.getElementById('work');
const file = form.elements.file, button = form.querySelector('button');
const SIZES = {'en-US': 6.2, 'zh-CN': 6.3};  // GB
const NAMES = {
  permission: text('Ask Windows for permission', '请求 Windows 授权'),
  copy: text('Copy the system files', '复制系统文件'),
  download: text('Download from Microsoft', '从微软下载'),
  upload: text('Read the image', '读取镜像文件'),
  install: text('Install Windows', '安装 Windows'),
  start: text('Start the desktop', '启动桌面'),
};
const STEPS = {local: ['permission', 'copy', 'start'], download: ['download', 'install', 'start'], image: ['upload', 'install', 'start']};
const NOTES = {
  permission: text('Look for a question of Windows, and choose Yes. It may be behind this window.', '请在 Windows 弹出的提示中选择“是”。提示可能被这个窗口挡住。'),
  download: text('You can close this page and come back.', '可以关闭这个页面，稍后再回来。'),
  upload: text('Leave this page open until the file is read.', '文件读取完之前请不要关闭页面。'),
};
const ERRORS = {
  permission: text('Without the permission the registry cannot be read. Try again, or download Windows.', '没有获得授权，无法读取注册表。可以重试，或改为下载。'),
  upload: text('The file did not arrive whole. Choose it again.', '文件没有传完，请重新选择。'),
  space: text('There is not enough space for this file.', '空间不足，放不下这个文件。'),
};

let source = '', filled = false, sending = false;

function shown() {
  const chosen = form.elements.source.value;
  document.getElementById('language').hidden = chosen !== 'download';
  file.hidden = chosen !== 'image';
  button.disabled = !chosen || (chosen === 'image' && !file.files.length);
  document.getElementById('size').textContent = `${SIZES[form.elements.language.value] ?? 6.3} GB`;
}

function fill(state) {
  filled = true;
  document.getElementById('local').hidden = !state.local;
  for (const [id, name] of Object.entries(state.languages)) form.elements.language.add(new Option(name, id));
  form.elements.language.value = chinese ? 'zh-CN' : 'en-US';
  form.elements.source.value = state.local ? 'local' : 'download';
}

function failed(error) {
  const box = document.getElementById('error');
  box.hidden = !error;
  box.querySelector('span').textContent = ERRORS[error] ?? text('That did not work.', '安装没有成功。');
  box.querySelector('small').textContent = ERRORS[error] ? '' : error;
}

function progress(state, phase) {
  const step = phase === 'working' ? state.step : 'start';
  source ||= {permission: 'local', copy: 'local', download: 'download', upload: 'image'}[step] ?? 'download';
  document.getElementById('doing').textContent = step === 'start' ? text('Almost there', '马上就好') : text('Setting up Windows', '正在准备 Windows');
  document.getElementById('note').textContent = NOTES[step] ?? '';
  const list = STEPS[source], now = list.indexOf(step);
  document.getElementById('steps').replaceChildren(...list.map((name, i) => {
    const item = document.createElement('li'), told = document.createElement('span');
    item.className = i < now ? 'done' : i === now ? 'now' : '';
    item.append(NAMES[name], told);
    if (i === now) {
      const bar = document.createElement('progress');
      if (state.total) {
        bar.max = state.total;
        bar.value = state.done;
        told.textContent = state.done >= state.total && name === 'download' ? text('checking', '正在校验')
          : `${(state.done / 1e9).toFixed(1)} / ${(state.total / 1e9).toFixed(1)} GB`;
      }
      item.append(bar);
    }
    return item;
  }));
}

let before = '';
async function look() {
  try {
    const answer = await fetch('/state', {cache: 'no-store'});
    if (answer.status === 401) return location.reload();
    const {phase, setup} = await answer.json();
    if (phase === 'desktop') return location.reload();  // this page's address shows it now
    if (!filled) fill(setup);
    if (phase === 'choose' && !sending) {
      if (before !== 'choose') {
        failed(setup.error);
        shown();
      }
      source = '';
    } else {
      progress(setup, phase);
    }
    form.hidden = phase !== 'choose' || sending;
    work.hidden = !form.hidden;
    before = phase;
  } catch {
    // Between the end of the setup and the start of the desktop nobody answers.
  }
  setTimeout(look, 700);
}

form.addEventListener('input', shown);
form.addEventListener('submit', async event => {
  event.preventDefault();
  source = form.elements.source.value;
  before = '';
  sending = true;
  form.hidden = true;
  work.hidden = false;
  progress({step: STEPS[source][0]}, 'working');
  try {
    const answer = source === 'image'
      ? await fetch('/image', {method: 'POST', body: file.files[0]})
      : await fetch('/install', {method: 'POST', body: JSON.stringify({source, language: form.elements.language.value})});
    if (!answer.ok) throw await answer.text();
  } catch (error) {
    if (typeof error === 'string') setTimeout(() => failed(error), 1000);
  }
  sending = false;
});
look();
