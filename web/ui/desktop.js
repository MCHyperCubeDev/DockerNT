import WinUIOnWeb from 'winuionweb';
import {show} from './start.js';
import Ball from './Ball.vue';
import Taskbar from './Taskbar.vue';
if (!location.pathname.startsWith('/app/')) show(Taskbar, {to: '#bar', plugins: [WinUIOnWeb]});  // a tab with one program has none
show(Ball, {plugins: [WinUIOnWeb]});
