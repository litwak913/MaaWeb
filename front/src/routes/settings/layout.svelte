<script lang="ts">
	import type { Snippet } from "svelte";
	import { navigate, route } from "sv-router/generated";
	import { cn } from "$lib/utils.js";
	import PlugIcon from "@lucide/svelte/icons/plug";
	import PaletteIcon from "@lucide/svelte/icons/palette";
	import WrenchIcon from "@lucide/svelte/icons/wrench";

	let { children }: { children: Snippet } = $props();

	// 设置页侧栏导航（Q11 裁决：子路由，URL 可直达；M3 配置读写进"高级"）
	const sections = [
		{ path: "/settings/connection", label: "连接", icon: PlugIcon },
		{ path: "/settings/appearance", label: "外观", icon: PaletteIcon },
		{ path: "/settings/advanced", label: "高级", icon: WrenchIcon },
	] as const;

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
				{item.label}
			</button>
		{/each}
	</nav>

	<!-- 移动端导航占一行，内容区收窄边距 -->
	<div class="min-w-0 flex-1 md:pl-2">
		{@render children()}
	</div>
</div>
