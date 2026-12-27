// The pages are in English and in Chinese: text('...', '...') picks one. For the pages made in web/ui, too.
'use strict';
const chinese = navigator.language.toLowerCase().startsWith('zh');
const text = (english, zh) => chinese ? zh : english;
if (chinese) document.documentElement.lang = 'zh-CN';
Object.assign(window, {webntText: text, webntChinese: chinese});
