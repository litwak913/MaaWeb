<script lang="ts">
	import { Router } from 'sv-router';
	import { navigate, route } from 'sv-router/generated';
	import * as Tabs from '$lib/components/ui/tabs/index.js';
	import * as Drawer from '$lib/components/ui/drawer/index.js';
	import { Button } from '$lib/components/ui/button/index.js';
	import MenuIcon from '@lucide/svelte/icons/menu';
	import ConnectionDot from '$lib/components/connection-dot.svelte';
	import { cn } from '$lib/utils.js';
	import { navItems } from '$lib/nav.js';
	import { t } from '$lib/i18n/index.svelte.js';

	let drawerOpen = $state(false);

	// 子路由（如 /settings/connection）归属其顶级导航项；未注册路径回退到长草，
	// 保证 Tabs 选中态始终有落点，且不会因设置页重定向而跳回长草
	const activePath = $derived.by(() => {
		const pathname = route.pathname;
		const matched = navItems.find((item) =>
			item.path === '/'
				? pathname === '/'
				: pathname === item.path || pathname.startsWith(`${item.path}/`)
		);
		return matched?.path ?? '/';
	});
	const activeLabel = $derived.by(() => {
		const matched = navItems.find((item) => item.path === activePath);
		return matched ? t(matched.labelKey) : 'MaaWeb';
	});

	// Tabs.Root 的 value 会先于导航结果更新；用本地状态受控，导航被拦下时还原选中态
	let tabValue = $state('');
	$effect(() => {
		tabValue = activePath;
	});

	async function onTabValueChange(value: string): Promise<void> {
		if (value === activePath) return;
		const target = value as (typeof navItems)[number]['path'];
		try {
			await navigate(target);
		} finally {
			if (activePath !== target) tabValue = activePath;
		}
	}
</script>

<div class="flex min-h-svh flex-col">
	<!-- 桌面（≥md）：全宽 Tabs 即页面最高层，选中值与 URL 双向同步 -->
	<Tabs.Root
		bind:value={tabValue}
		onValueChange={onTabValueChange}
		class="hidden w-full border-b bg-background md:flex"
	>
		<!-- Root 基类在横向模式是 flex-col（垂直页签用），故 List 与状态点
			包一层横向行容器，避免状态点被排到第二行 -->
		<div class="flex w-full items-center">
			<Tabs.List variant="line" class="min-w-0 flex-1 px-2">
				{#each navItems as item (item.path)}
					<Tabs.Trigger value={item.path}>
						<item.icon />
						{t(item.labelKey)}
					</Tabs.Trigger>
				{/each}
			</Tabs.List>
			<ConnectionDot />
		</div>
	</Tabs.Root>

	<!-- 移动（<md）：汉堡顶栏 + 左侧 Drawer（拇指可达，便于单手操作） -->
	<header class="flex items-center gap-1 border-b bg-background px-1 py-1 md:hidden">
		<Button
			variant="ghost"
			size="icon"
			aria-label={t('Web.Nav.Open')}
			onclick={() => (drawerOpen = true)}
		>
			<MenuIcon />
		</Button>
		<span class="text-sm font-medium">{activeLabel}</span>
		<ConnectionDot />
	</header>

	<Drawer.Root bind:open={drawerOpen} direction="left">
		<Drawer.Content>
			<Drawer.Header>
				<Drawer.Title>MaaWeb</Drawer.Title>
				<Drawer.Description class="sr-only">{t('Web.Nav.SwitchPage')}</Drawer.Description>
			</Drawer.Header>
			<nav class="flex flex-col gap-1 px-2 pb-4">
				{#each navItems as item (item.path)}
					<Button
						variant="ghost"
						class={cn('w-full justify-start', item.path === activePath && 'bg-muted font-semibold')}
						onclick={() => {
							drawerOpen = false;
							if (item.path !== activePath) void navigate(item.path);
						}}
					>
						<item.icon data-icon="inline-start" />
						{t(item.labelKey)}
					</Button>
				{/each}
			</nav>
		</Drawer.Content>
	</Drawer.Root>

	<main class="flex-1">
		<Router />
	</main>
</div>
