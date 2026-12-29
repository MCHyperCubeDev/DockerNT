import vue from '@vitejs/plugin-vue';
import {defineConfig} from 'vite';

// Into web/desktop/ui, which gateway.py serves. The names are plain: the pages in web/desktop have them.
export default defineConfig({
  plugins: [vue()],
  base: '/ui/',
  build: {
    outDir: '../desktop/ui',
    emptyOutDir: true,
    cssCodeSplit: false,
    chunkSizeWarningLimit: 5000,
    rollupOptions: {
      input: {login: 'login.js', setup: 'setup.js', desktop: 'desktop.js', apps: 'apps.js', settings: 'settings.js'},
      output: {entryFileNames: '[name].js', chunkFileNames: '[name]-[hash].js', assetFileNames: '[name][extname]'},
    },
  },
});
