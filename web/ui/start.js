import {createApp} from 'vue';
import 'winuionweb/style.css';
import './pages.css';

// WinUI's dark theme, where nothing else is said: the desktop's surroundings are dark too.
export const show = (page, theme = 'dark') => {
  document.documentElement.classList.add(`theme-${theme}`);
  document.documentElement.dataset.theme = theme;
  createApp(page).mount('#app');
};
