<script lang="ts">
	import type { Snippet } from 'svelte';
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
		{ path: '/tools/minigame', labelKey: 'Toolbox.MiniGame.Title' },
		{ path: '/tools/tutorial-challenge', labelKey: 'Toolbox.TutorialChallenge.Title' }
	] as const satisfies readonly { path: string; labelKey: MessageKey }[];

	// /tools 由 index 重定向，跳转期间先选中默认工具
	const activePath = $derived.by(() => {
		const matched = TOOL_TABS.find((tab) => tab.path === route.pathname);
		return matched?.path ?? '/tools/peep';
	});

	let tabBar: HTMLDivElement | null = $state(null);

	// 仅挂到选中项。首次显示和窗口变窄时只滚动工具栏，保留页面滚动位置。
	function keepTabVisible(active: HTMLElement) {
		const bar = tabBar;
		if (!bar) return;

		const observer = new ResizeObserver(() => {
			const barRect = bar.getBoundingClientRect();
			const activeRect = active.getBoundingClientRect();
			const inset = 4; // 与列表 px-1 对齐，给键盘焦点框留出空间
			if (activeRect.left < barRect.left + inset) {
				bar.scrollLeft -= barRect.left + inset - activeRect.left;
			} else if (activeRect.right > barRect.right - inset) {
				bar.scrollLeft += activeRect.right - (barRect.right - inset);
			}
		});
		observer.observe(bar);
		observer.observe(active);
		return () => observer.disconnect();
	}
</script>

<Tabs.Root
	value={activePath}
	onValueChange={(value) => {
		if (value !== activePath) {
			void navigate(value as (typeof TOOL_TABS)[number]['path']);
		}
	}}
	class="min-h-[calc(100svh-3rem)] gap-4 p-4"
>
	<div bind:this={tabBar} class="shrink-0 overflow-x-auto py-1">
		<Tabs.List aria-label={t('Toolbox.Title')} class="mx-auto flex h-9 w-max justify-center px-1">
			{#each TOOL_TABS as tab (tab.path)}
				<Tabs.Trigger
					value={tab.path}
					class="flex-none px-3"
					{@attach tab.path === activePath ? keepTabVisible : undefined}
				>
					{t(tab.labelKey)}
				</Tabs.Trigger>
			{/each}
		</Tabs.List>
	</div>

	<Tabs.Content value={activePath} class="flex min-h-0 flex-col">
		{@render children()}
	</Tabs.Content>
</Tabs.Root>
