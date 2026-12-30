<script lang="ts">
	import type { Snippet } from 'svelte';
	import { tick } from 'svelte';
	import * as Tabs from '$lib/components/ui/tabs/index.js';
	import { navigate, route } from 'sv-router/generated';
	import { t, type MessageKey } from '$lib/i18n/index.svelte.js';

	let { children }: { children: Snippet } = $props();

	/** Tab 顺序对齐 MaaWpfGui ToolboxView；子路由即各工具页 */
	const TOOL_TABS = [
		{ path: '/tools/recruit', labelKey: 'Recruit.Recognition.Title' },
		{ path: '/tools/operbox', labelKey: 'OperBox.Title' },
		{ path: '/tools/depot', labelKey: 'Depot.Title' },
		{ path: '/tools/gacha', labelKey: 'TaskQueue.Task.Gacha' },
		{ path: '/tools/peep', labelKey: 'Gacha.Peep.Title' },
		{ path: '/tools/minigame', labelKey: 'Toolbox.MiniGame.Title' }
	] as const satisfies readonly { path: string; labelKey: MessageKey }[];

	// 未命中子路由时（/tools 由 index 重定向）选中默认落点，保证下划线始终有落点
	const activePath = $derived.by(() => {
		const matched = TOOL_TABS.find((tab) => tab.path === route.pathname);
		return matched?.path ?? '/tools/peep';
	});

	let tabBar: HTMLDivElement | null = $state(null);

	// 窄屏 Tab 栏横向滚动：深链/切换后把选中项滚进可视区（只动 Tab 栏，不滚页面）
	$effect(() => {
		const current = activePath;
		void current;
		void tick().then(() => {
			const bar = tabBar;
			if (!bar) {
				return;
			}
			const active = bar.querySelector<HTMLElement>('[data-state="active"]');
			if (!active) {
				return;
			}
			const barRect = bar.getBoundingClientRect();
			const activeRect = active.getBoundingClientRect();
			if (activeRect.left < barRect.left) {
				bar.scrollLeft -= barRect.left - activeRect.left;
			} else if (activeRect.right > barRect.right) {
				bar.scrollLeft += activeRect.right - barRect.right;
			}
		});
	});
</script>

<div class="flex min-h-[calc(100svh-3rem)] flex-col p-4">
	<Tabs.Root
		value={activePath}
		onValueChange={(value) => {
			if (value !== activePath) {
				void navigate(value as (typeof TOOL_TABS)[number]['path']);
			}
		}}
		class="shrink-0"
	>
		<div bind:this={tabBar} class="overflow-x-auto py-1">
			<Tabs.List class="mx-auto flex h-9 w-max justify-center px-1">
				{#each TOOL_TABS as tab (tab.path)}
					<Tabs.Trigger value={tab.path} class="flex-none px-3">
						{t(tab.labelKey)}
					</Tabs.Trigger>
				{/each}
			</Tabs.List>
		</div>
	</Tabs.Root>

	<div class="flex min-h-0 flex-1 flex-col pt-4">
		{@render children()}
	</div>
</div>
