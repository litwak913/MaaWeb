<script lang="ts">
	import { get } from 'svelte/store';
	import { createVirtualizer } from '@tanstack/svelte-virtual';
	import * as Card from '$lib/components/ui/card/index.js';
	import * as Empty from '$lib/components/ui/empty/index.js';
	import { Button } from '$lib/components/ui/button/index.js';
	import { Spinner } from '$lib/components/ui/spinner/index.js';
	import UnlinkIcon from '@lucide/svelte/icons/unlink';
	import { getStatus } from '$lib/api/status.svelte.js';
	import { runLog } from '$lib/api/run-log.svelte.js';
	import { isCopilotChain, tasksSession } from '$lib/api/tasks.svelte.js';
	import { t } from '$lib/i18n/index.svelte.js';
	import LogCard from './log-card.svelte';
	import RunSummary from './run-summary.svelte';

	let { scope = 'all' }: { scope?: 'all' | 'copilot' } = $props();
	const entries = $derived(
		scope === 'all'
			? runLog.entries
			: runLog.entries.filter(
					(entry) =>
						entry.run_source === 'tool' &&
						(isCopilotChain(entry.task_chain) ||
							entry.chains?.some((chain) => isCopilotChain(chain.task_chain)))
				)
	);
	let scrollEl: HTMLDivElement | null = $state(null);
	let follow = $state(true);
	const connected = $derived(getStatus()?.connected === true);
	const disconnectDisabled = $derived(
		tasksSession.running ||
			tasksSession.linking ||
			tasksSession.starting ||
			tasksSession.stopping ||
			tasksSession.disconnecting
	);

	const virtualizer = createVirtualizer<HTMLDivElement, HTMLDivElement>({
		getScrollElement: () => scrollEl,
		count: 0,
		estimateSize: () => 44,
		// 下一帧再校正行高，避免批量追加日志或快速滚动时在 ResizeObserver 内反复触发布局。
		useAnimationFrameWithResizeObserver: true,
		overscan: 8,
		getItemKey: (index) => entries[index]?.id ?? index
	});

	// 条目数量或队尾 id 变化都同步给虚拟列表（环形缓冲满 1000 后长度不变但内容位移）
	$effect(() => {
		const count = entries.length;
		if (count > 0) {
			void entries[count - 1]?.id;
		}
		const instance = get(virtualizer);
		instance.setOptions({
			count,
			getItemKey: (index) => entries[index]?.id ?? index
		});
	});

	// near-bottom 跟随：依赖列表长度（含环形缓冲位移的队尾 id），距底 <48px 才滚底
	$effect(() => {
		const count = entries.length;
		if (count === 0) {
			if (!follow) {
				follow = true;
			}
			return;
		}
		void entries[count - 1]?.id;
		const el = scrollEl;
		if (!follow || !el) {
			return;
		}
		queueMicrotask(() => {
			if (follow && scrollEl === el) {
				// 多行标签等条目的实测高度可能超过估值，由虚拟列表在测量后校正滚动位置。
				get(virtualizer).scrollToEnd();
			}
		});
	});

	function handleScroll(): void {
		const el = scrollEl;
		if (!el) {
			return;
		}
		follow = el.scrollHeight - el.scrollTop - el.clientHeight < 48;
	}

	function measureRow(node: HTMLDivElement, index: number) {
		node.setAttribute('data-index', String(index));
		const instance = get(virtualizer);
		instance.measureElement(node);
		return {
			update(nextIndex: number) {
				node.setAttribute('data-index', String(nextIndex));
				instance.measureElement(node);
			},
			destroy() {
				instance.measureElement(null);
			}
		};
	}
</script>

<Card.Root class="flex h-full min-h-0 flex-col">
	<Card.Header class="flex flex-row items-center justify-between gap-2">
		<Card.Title>{t('Web.Tasks.LogTitle')}</Card.Title>
		{#if scope === 'all' && connected}
			<Button
				variant="outline"
				size="sm"
				disabled={disconnectDisabled}
				title={t('Web.Tasks.DisconnectHint')}
				onclick={() => void tasksSession.disconnect()}
			>
				{#if tasksSession.disconnecting}
					<Spinner data-icon="inline-start" />
					{t('Web.Tasks.Disconnecting')}
				{:else}
					<UnlinkIcon data-icon="inline-start" />
					{t('Web.Tasks.Disconnect')}
				{/if}
			</Button>
		{/if}
	</Card.Header>
	<Card.Content class="flex min-h-0 flex-1 flex-col overflow-hidden p-0">
		{#if scope === 'all' && tasksSession.summary}
			<div class="shrink-0 border-b border-border/60 p-2" data-run-summary="completed">
				<RunSummary summary={tasksSession.summary} />
			</div>
		{:else if scope === 'all' && tasksSession.running && !tasksSession.toolRun && tasksSession.chains.length > 0}
			<div class="shrink-0 border-b border-border/60 p-2" data-run-summary="live">
				<RunSummary summary={{ chains: tasksSession.chains }} live />
			</div>
		{/if}
		{#if entries.length === 0}
			<Empty.Root class="min-h-0 flex-1">
				<Empty.Header>
					<Empty.Description>{t('Web.Tasks.LogPlaceholder')}</Empty.Description>
				</Empty.Header>
			</Empty.Root>
		{:else}
			<!-- 窄屏单列没有固定行高，限制滚动区高度以免多行日志撑开整个虚拟列表。 -->
			<div
				bind:this={scrollEl}
				onscroll={handleScroll}
				class="min-h-0 flex-1 overflow-y-auto px-2 py-1 max-lg:max-h-[60svh]"
			>
				<div class="relative w-full" style={`height: ${$virtualizer.getTotalSize()}px`}>
					{#each $virtualizer.getVirtualItems() as row (row.key)}
						{@const entry = entries[row.index]}
						<div
							class="absolute top-0 left-0 w-full"
							style={`transform: translateY(${row.start}px)`}
							use:measureRow={row.index}
						>
							{#if entry}
								{#if entry.kind === 'completed'}
									<RunSummary
										summary={{
											ts: entry.at.getTime(),
											duration_ms: entry.duration_ms ?? 0,
											finished_tasks: entry.finished_tasks ?? [],
											chains: entry.chains ?? []
										}}
									/>
								{:else}
									<LogCard {entry} />
								{/if}
							{/if}
						</div>
					{/each}
				</div>
			</div>
		{/if}
	</Card.Content>
</Card.Root>
