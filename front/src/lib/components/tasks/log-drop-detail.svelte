<script lang="ts">
	import { onMount } from 'svelte';
	import PackageIcon from '@lucide/svelte/icons/package';
	import { items, itemName } from '$lib/api/items.svelte.js';
	import ItemIcon from '$lib/components/resources/item-icon.svelte';
	import type { DropStat } from '$lib/tasks/subtask-log.js';

	let { stats }: { stats: DropStat[] } = $props();

	onMount(() => {
		if (!items.catalog && !items.loading && stats.some((drop) => drop.id)) {
			void items.loadCatalog();
		}
	});
</script>

<ul class="grid grid-cols-[repeat(auto-fit,minmax(4.5rem,1fr))] gap-2 text-center text-xs">
	{#each stats as drop, index (index)}
		{@const item = items.byId.get(drop.id)}
		<li class="flex min-w-0 flex-col items-center gap-0.5 wrap-anywhere">
			{#if item}
				<ItemIcon {item} class="size-8" />
			{:else}
				<span
					class="flex size-8 items-center justify-center text-muted-foreground"
					aria-hidden="true"
				>
					<PackageIcon class="size-5" />
				</span>
			{/if}
			<span class="flex-1">{item && !drop.furniture ? itemName(item) : drop.name}</span>
			<strong class="tabular-nums">{drop.quantity}</strong>
			{#if drop.addQuantity > 0}
				<span class="text-muted-foreground tabular-nums">(+{drop.addQuantity})</span>
			{/if}
		</li>
	{/each}
</ul>
