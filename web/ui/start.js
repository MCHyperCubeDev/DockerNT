import {createApp} from 'vue';
import 'winuionweb/style.css';
import './pages.css';

// WinUI's dark theme, where nothing else is said: the desktop's surroundings are dark too.
// plugins: the whole of WinUIonWeb, for what it has no other name for (the items of a menu).
export const show = (page, {theme = 'dark', to = '#app', plugins = []} = {}) => {
  document.documentElement.classList.add(`theme-${theme}`);
  document.documentElement.dataset.theme = theme;
  return plugins.reduce((app, one) => app.use(one), createApp(page)).mount(to);
};
