import {createApp} from 'vue';
import 'winuionweb/style.css';
import './pages.css';

// WinUI's dark theme: the desktop's surroundings are dark too.
document.documentElement.classList.add('theme-dark');
document.documentElement.dataset.theme = 'dark';
export const show = page => createApp(page).mount('#app');
