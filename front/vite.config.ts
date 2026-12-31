import { svelteDevtools } from '@sveltejs/vite-devtools-svelte';
import tailwindcss from '@tailwindcss/vite';
import { svelte } from '@sveltejs/vite-plugin-svelte';
import { defineConfig } from 'vite';
import { router } from 'sv-router/vite-plugin';
import path from 'path';

// webui daemon 地址；默认 loopback 免 token，可用 MAAWEB_DEV_SERVER 覆盖
const webui = process.env.MAAWEB_DEV_SERVER ?? 'http://127.0.0.1:9527';

// https://vite.dev/config/
export default defineConfig({
	devtools: {
		// Remove this `apply` property to enable devtools for build as well
		apply: 'serve',
		clientAuth: true
	},
	plugins: [svelteDevtools(), tailwindcss(), svelte(), router()],
	server: { proxy: { '/api': webui, '/ws': { target: webui, ws: true } } },
	resolve: {
		alias: {
			$lib: path.resolve('./src/lib')
		}
	}
});
