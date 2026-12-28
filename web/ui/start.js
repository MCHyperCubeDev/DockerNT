import {createApp} from 'vue';
import 'winuionweb/style.css';
import './pages.css';

// WinUI's dark theme: the desktop's surroundings are dark too.
document.documentElement.classList.add('theme-dark');
document.documentElement.dataset.theme = 'dark';
// plugins: the whole of WinUIonWeb, for what it has no other name for (the items of a menu).
export const show = (page, to = '#app', ...plugins) => plugins.reduce((app, one) => app.use(one), createApp(page)).mount(to);
