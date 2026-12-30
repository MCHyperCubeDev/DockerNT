<script>
const {webntText: text} = window;
const PAGES = [
  {Tag: 'display', Content: text('Display & connection', '显示与连接'), Icon: '\uE7F4'},
  {Tag: 'system', Content: text('Time & restart', '时间与重启'), Icon: '\uE917'},
  {Tag: 'admin', Content: text('Administrator', '管理员'), Icon: '\uE7EF'},
  {Tag: 'about', Content: text('About', '关于'), Icon: '\uE946'},
];
</script>

<script setup>
// What can be set, for this browser and for the server: web/desktop/settings.py has the other side. The layout is WinUIonWeb's
// own for this: NavigationView with a page of SettingsCards (SettingsPage.vue) in a Frame, whose Entrance transition brings the next one.
import {onMounted, ref, shallowRef} from 'vue';
import {AcrylicBrush, Border, createEntranceNavigationTransitionInfo, Frame, NavigationView} from 'winuionweb';
import SettingsPage, {as_it_is, look, state} from './SettingsPage.vue';

const page = shallowRef(PAGES.find(p => p.Tag === location.hash.slice(1)) ?? PAGES[0]), frame = ref(), paper = ref('');

// Where this was opened from. Only our own pages.
const from = new URLSearchParams(location.search).get('from') ?? '/';
const back = () => location.assign(/^\/(apps|app\/(start\/)?\w+)?(\?[\w=&.-]*)?$/.test(from) ? from : '/');

const show = info => frame.value.NavigateToType(SettingsPage, page.value.Tag, {TransitionInfoOverride: info, IsNavigationStackEnabled: false});
function choose(item) {
  if (!item?.Tag || item.Tag === page.value.Tag) return;
  page.value = item;
  history.replaceState(null, '', `${location.search}#${item.Tag}`);
  show(createEntranceNavigationTransitionInfo());
}
onMounted(async () => {
  show(null);
  await look();
  if (state.value) as_it_is();
  const answer = await fetch('/settings/wallpaper').catch(() => null);
  if (answer?.ok) paper.value = '/settings/wallpaper';
});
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
      <Frame ref="frame" />
    </NavigationView>
  </div>
</template>

<style scoped>
/* Only where things are: how they look is the library's. */
#wallpaper { position: fixed; inset: 0; background: center / cover }
#mica { position: fixed; inset: -1px }
#settings, #settings :deep(*) { box-sizing: border-box }  /* which the library counts on */
#settings { position: fixed; inset: 0 }
</style>
