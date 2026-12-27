// The pages are in English; elements with data-zh have their Chinese text there.
'use strict';
const chinese = navigator.language.toLowerCase().startsWith('zh');
const text = (english, zh) => chinese ? zh : english;
if (chinese) {
  document.documentElement.lang = 'zh-CN';
  for (const e of document.querySelectorAll('[data-zh]')) e.textContent = e.dataset.zh;
  for (const e of document.querySelectorAll('[data-zh-title]')) e.title = e.dataset.zhTitle;
}
