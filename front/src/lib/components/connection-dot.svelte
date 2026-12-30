<script lang="ts">
	import { navigate } from 'sv-router/generated';
	import { ws } from '$lib/api/ws.svelte.js';
	import { cn } from '$lib/utils.js';
	import { t } from '$lib/i18n/index.svelte.js';

	// 顶栏连接状态点：绿=在线、黄=重连中、灰=离线/未授权；点击跳 Debug 页
	const meta = $derived.by(() => {
		switch (ws.connection) {
			case 'online':
				return { cls: 'bg-emerald-500', labelKey: 'Web.Connection.Status.Online' as const };
			case 'connecting':
			case 'reconnecting':
				return {
					cls: 'animate-pulse bg-amber-500',
					labelKey: 'Web.Connection.Status.Reconnecting' as const
				};
			case 'offline':
				return {
					cls: 'bg-muted-foreground/40',
					labelKey: 'Web.Connection.Status.Offline' as const
				};
			case 'unauthorized':
				return {
					cls: 'bg-muted-foreground/40',
					labelKey: 'Web.Connection.Status.Unauthorized' as const
				};
		}
	});
	const label = $derived(t(meta.labelKey));
</script>

<button
	type="button"
	onclick={() => navigate('/debug')}
	title={label}
	aria-label={t('Web.Connection.Status.Aria', { status: label })}
	class="mx-2 flex size-6 shrink-0 items-center justify-center rounded-md outline-none
		focus-visible:ring-2 focus-visible:ring-ring/50"
>
	<span class={cn('inline-block size-2 rounded-full', meta.cls)}></span>
</button>
