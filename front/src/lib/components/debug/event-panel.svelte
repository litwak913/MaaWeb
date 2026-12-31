<script lang="ts">
	import { Button } from '$lib/components/ui/button/index.js';
	import { cn } from '$lib/utils.js';
	import { ws } from '$lib/api/ws.svelte.js';
	import { debugEvents } from '$lib/api/debug-events.svelte.js';
	import { getStatus, refreshStatus } from '$lib/api/status.svelte.js';
	import type { WsEventType } from '$lib/api/types.js';
	import { formatClock, t } from '$lib/i18n/index.svelte.js';

	const typeList: WsEventType[] = [
		'connection',
		'task_chain',
		'subtask',
		'async_call',
		'completed',
		'recruit',
		'operbox',
		'depot',
		'start_failed',
		'heartbeat'
	];

	const TYPE_STYLES: Record<WsEventType, string> = {
		recruit: 'bg-primary/10 text-primary',
		operbox: 'bg-primary/10 text-primary',
		depot: 'bg-primary/10 text-primary',
		heartbeat: 'bg-muted text-muted-foreground',
		connection: 'bg-blue-500/15 text-blue-600 dark:text-blue-400',
		task_chain: 'bg-violet-500/15 text-violet-600 dark:text-violet-400',
		subtask: 'bg-foreground/10 text-foreground',
		async_call: 'bg-amber-500/15 text-amber-600 dark:text-amber-400',
		completed: 'bg-emerald-500/15 text-emerald-600 dark:text-emerald-400',
		start_failed: 'bg-rose-500/15 text-rose-600 dark:text-rose-400'
	};

	const enabled = $state<Record<WsEventType, boolean>>({
		connection: true,
		task_chain: true,
		subtask: true,
		async_call: true,
		completed: true,
		recruit: true,
		operbox: true,
		depot: true,
		start_failed: true,
		heartbeat: false // 默认折叠，只显计数
	});
	let scrollEl: HTMLDivElement | null = $state(null);

	const visible = $derived(debugEvents.events.filter((event) => enabled[event.type]));
	const snapshot = $derived(getStatus());

	// 滚动跟随：用户贴近底部时自动跟随，上翻浏览时不打扰
	$effect(() => {
		if (visible.length === 0) return;
		const el = scrollEl;
		if (!el) {
			return;
		}
		const nearBottom = el.scrollHeight - el.scrollTop - el.clientHeight < 48;
		if (nearBottom) {
			queueMicrotask(() => el.scrollTo({ top: el.scrollHeight }));
		}
	});

	function clearBuffer() {
		debugEvents.clear();
	}
</script>

<div class="flex flex-col gap-3">
	<div class="flex flex-wrap items-center gap-2">
		<h1 class="mr-auto text-lg font-semibold">{t('Web.Debug.Title')}</h1>
		<span class="font-mono text-xs text-muted-foreground">
			{ws.connection} · webui v{snapshot?.webui_version ?? '—'} · core:
			{snapshot?.core_loaded ? (snapshot.core_version ?? '?') : t('Web.Debug.CoreNotLoaded')}
		</span>
		<Button variant="outline" size="sm" onclick={() => void refreshStatus()}>
			{t('Web.Debug.RefreshSnapshot')}
		</Button>
		<Button variant="ghost" size="sm" onclick={clearBuffer}>{t('Common.Clear')}</Button>
	</div>

	<div class="flex flex-wrap gap-1.5">
		{#each typeList as type (type)}
			<button
				type="button"
				onclick={() => (enabled[type] = !enabled[type])}
				aria-pressed={enabled[type]}
				class={cn(
					'rounded-full border px-2.5 py-0.5 font-mono text-xs transition-colors',
					enabled[type]
						? 'bg-secondary text-secondary-foreground'
						: 'text-muted-foreground hover:bg-secondary/60'
				)}
			>
				{type}{type === 'heartbeat' ? ` · ${debugEvents.heartbeatCount}` : ''}
			</button>
		{/each}
	</div>

	<div
		bind:this={scrollEl}
		class="max-h-[65vh] overflow-y-auto rounded-lg border bg-card font-mono text-xs"
	>
		{#each visible as event (event.id)}
			<div class="flex items-start gap-2 border-b px-3 py-1.5 last:border-b-0">
				<span class="shrink-0 text-muted-foreground tabular-nums">
					{formatClock(event.at)}
				</span>
				<span class={cn('shrink-0 rounded px-1.5', TYPE_STYLES[event.type])}>{event.type}</span>
				<span class="min-w-0 break-all text-muted-foreground">{JSON.stringify(event.data)}</span>
			</div>
		{:else}
			<p class="p-3 font-sans text-sm text-muted-foreground">
				{t('Web.Debug.Waiting')}
			</p>
		{/each}
	</div>
</div>
