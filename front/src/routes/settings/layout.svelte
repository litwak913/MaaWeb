<script lang="ts">
	import type { Snippet } from "svelte";
	import { navigate, route } from "sv-router/generated";
	import { cn } from "$lib/utils.js";
	import Gamepad2Icon from "@lucide/svelte/icons/gamepad-2";
	import PlugIcon from "@lucide/svelte/icons/plug";
	import PaletteIcon from "@lucide/svelte/icons/palette";
	import WrenchIcon from "@lucide/svelte/icons/wrench";
	import { t, type MessageKey } from "$lib/i18n/index.svelte.js";

	let { children }: { children: Snippet } = $props();

	// 设置页侧栏导航（Q11 裁决：子路由，URL 可直达；M3 配置读写进"高级"）
	const sections = [
		{ path: "/settings/game", labelKey: "Settings.Game.Title", icon: Gamepad2Icon },
		{ path: "/settings/connection", labelKey: "Settings.Connection.Title", icon: PlugIcon },
		{ path: "/settings/appearance", labelKey: "Settings.Theme", icon: PaletteIcon },
		{ path: "/settings/advanced", labelKey: "Settings.Advanced.Title", icon: WrenchIcon },
	] as const satisfies readonly {
		path: string;
		labelKey: MessageKey;
		icon: typeof PlugIcon;
	}[];

	const active = $derived(
		sections.some((item) => item.path === route.pathname)
			? route.pathname
			: "/settings/connection",
	);
</script>

<div class="flex flex-col gap-4 p-4 md:flex-row">
	<!-- 桌面（≥md）：左侧分栏 -->
	<nav class="flex flex-row gap-1 md:w-44 md:shrink-0 md:flex-col">
		{#each sections as item (item.path)}
			<button
				type="button"
				onclick={() => navigate(item.path)}
				aria-current={item.path === active ? "page" : undefined}
				class={cn(
					"flex items-center gap-2 rounded-md px-3 py-1.5 text-sm transition-colors",
					item.path === active
						? "bg-muted font-semibold"
						: "text-muted-foreground hover:bg-muted/60 hover:text-foreground",
				)}
			>
				<item.icon class="size-4" />
				{t(item.labelKey)}
			</button>
		{/each}
	</nav>

	<!-- 移动端导航占一行，内容区收窄边距 -->
	<div class="min-w-0 flex-1 md:pl-2">
		{@render children()}
	</div>
</div>
