import {defineConfig, loadEnv} from 'vite';
import vue from '@vitejs/plugin-vue';

export default defineConfig(({mode}) => {
  const target = loadEnv(
    mode,
    process.cwd(),
    'API_PROXY_TARGET',
  ).API_PROXY_TARGET;
  return {
    plugins: [vue()],
    server: {proxy: target ? {'/api': target} : undefined},
  };
});
