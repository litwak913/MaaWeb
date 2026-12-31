<script lang="ts">
	import './app.css';
	import AppShell from '$lib/components/layout/app-shell.svelte';
	import AuthGate from '$lib/components/auth-gate.svelte';
	import { captureTokenFromUrl } from '$lib/api/token.js';
	import { probeAuth } from '$lib/api/client.js';
	import { ws } from '$lib/api/ws.svelte.js';
	import { debugEvents } from '$lib/api/debug-events.svelte.js';
	import { initScans } from '$lib/api/recognition.svelte.js';
	import { runLog } from '$lib/api/run-log.svelte.js';
	import { tasksSession } from '$lib/api/tasks.svelte.js';
	import { Toaster } from '$lib/components/ui/sonner/index.js';
	import * as Tooltip from '$lib/components/ui/tooltip/index.js';
	import { ModeWatcher } from 'mode-watcher';

	// 启动流程：捕获 URL token → 探针 → 决定进门页还是开壳。
	// 探针非 401 的失败（daemon 未起等）也放行进壳，由状态点与 WS 退避兜底。
	captureTokenFromUrl();
	// Debug 事件缓冲从应用启动即开始收集，不随 Debug 页挂载/卸载
	debugEvents.start();
	// 运行日志流同样应用级常驻，切页面不丢历史
	runLog.start();
	// 队列会话：监听 WS 重连自拉 status/队列，页面切换不丢运行态
	tasksSession.init();
	initScans();

	let authState = $state<'checking' | 'authorized' | 'unauthorized'>('checking');

	void probeAuth().then((result) => {
		if (result === 'unauthorized') {
			authState = 'unauthorized';
		} else {
			authState = 'authorized';
			ws.start();
		}
	});

	// 中途 token 轮换：WS 探针转 unauthorized 时同样要进门页
	const gateNeeded = $derived(authState === 'unauthorized' || ws.connection === 'unauthorized');

	function onGateResolved() {
		ws.resume();
		authState = 'authorized';
	}
</script>

<ModeWatcher />
<Toaster />
{#if authState === 'checking'}
	<!-- 启动探针毫秒级完成，留白即可 -->
{:else if gateNeeded}
	<AuthGate onresolved={onGateResolved} />
{:else}
	<Tooltip.Provider>
		<AppShell />
	</Tooltip.Provider>
{/if}
