<script module lang="ts">
	// 点击固定后仍可悬停另一条日志；同一时间只允许一个详情浮层。
	let active = $state<symbol>();
</script>

<script lang="ts">
	import { onDestroy, type Snippet } from 'svelte';
	import InfoIcon from '@lucide/svelte/icons/info';
	import XIcon from '@lucide/svelte/icons/x';
	import { buttonVariants } from '$lib/components/ui/button/index.js';
	import * as Popover from '$lib/components/ui/popover/index.js';
	import { t } from '$lib/i18n/index.svelte.js';

	let {
		enabled,
		title,
		children,
		detail
	}: {
		enabled: boolean;
		title: string;
		children: Snippet;
		detail: Snippet;
	} = $props();

	const id = Symbol();
	let trigger = $state<HTMLButtonElement | null>(null);

	// 宽屏从左侧弹出避免遮挡相邻日志行（方便固定后直接悬停下一行）；窄屏回退到底部自适应翻转。
	const sideQuery = window.matchMedia('(min-width: 640px)');
	let wide = $state(sideQuery.matches);
	$effect(() => {
		const update = () => (wide = sideQuery.matches);
		sideQuery.addEventListener('change', update);
		return () => sideQuery.removeEventListener('change', update);
	});

	function setOpen(open: boolean) {
		if (open) active = id;
		else if (active === id) active = undefined;
	}

	// 虚拟列表有 overscan，卡片滚出可视区时可能尚未卸载，及时释放焦点和图片。
	$effect(() => {
		if (active !== id || !trigger) return;
		const observer = new IntersectionObserver(([entry]) => {
			if (!entry.isIntersecting) setOpen(false);
		});
		observer.observe(trigger);
		return () => observer.disconnect();
	});
	onDestroy(() => setOpen(false));
</script>

{#if enabled}
	<Popover.Root bind:open={() => active === id, setOpen}>
		<Popover.Trigger
			bind:ref={trigger}
			type="button"
			openOnHover
			openDelay={300}
			closeDelay={160}
			class="flex min-w-0 flex-1 cursor-pointer items-start gap-1 rounded-sm text-left outline-none hover:bg-muted/50 focus-visible:ring-2 focus-visible:ring-ring"
		>
			<span class="min-w-0 flex-1">{@render children()}</span>
			<InfoIcon class="mt-0.5 size-4 shrink-0 text-muted-foreground" aria-hidden="true" />
			<span class="sr-only">{title}</span>
		</Popover.Trigger>
		<Popover.Content
			aria-label={title}
			side={wide ? 'left' : 'bottom'}
			sideOffset={6}
			collisionPadding={12}
			class="max-h-[min(65dvh,var(--bits-popover-content-available-height,var(--bits-floating-available-height,65dvh)))] w-[26rem] max-w-[calc(100vw-1.5rem)]"
		>
			<div class="flex items-center justify-between gap-2">
				<Popover.Title>{title}</Popover.Title>
				<Popover.Close
					class={buttonVariants({ variant: 'ghost', size: 'icon-xs' })}
					aria-label={t('Web.Log.Detail.Close')}
				>
					<XIcon />
				</Popover.Close>
			</div>
			<div class="min-h-0 overflow-y-auto overscroll-contain">
				{@render detail()}
			</div>
		</Popover.Content>
	</Popover.Root>
{:else}
	<div class="min-w-0 flex-1">{@render children()}</div>
{/if}
