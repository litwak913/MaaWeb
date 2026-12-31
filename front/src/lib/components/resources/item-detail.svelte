<script lang="ts">
	import { itemName, itemCategory, itemQuantity, items } from '$lib/api/items.svelte.js';
	import type { ResourceItem } from '$lib/api/types.js';
	import ItemIcon from './item-icon.svelte';
	import { Badge } from '$lib/components/ui/badge/index.js';
	import * as Dialog from '$lib/components/ui/dialog/index.js';
	import * as Field from '$lib/components/ui/field/index.js';
	import { Input } from '$lib/components/ui/input/index.js';
	import { t } from '$lib/i18n/index.svelte.js';

	let {
		id,
		item,
		stock,
		debug = false,
		onclose
	}: {
		id: string;
		item?: ResourceItem;
		stock: number | null;
		debug?: boolean;
		onclose: () => void;
	} = $props();
	let target = $state<number>();
	const need = $derived(
		stock !== null && target !== undefined && Number.isSafeInteger(target) && target >= 0
			? Math.max(0, target - stock)
			: null
	);
</script>

<Dialog.Root
	open
	onOpenChange={(open) => {
		if (!open) onclose();
	}}
>
	<Dialog.Content class="max-h-[85dvh] overflow-y-auto sm:max-w-md">
		<Dialog.Header>
			<ItemIcon {item} class="size-24" />
			<Dialog.Title>{item ? itemName(item) : id}</Dialog.Title>
			<Dialog.Description class="break-all">
				{#if item}
					{id} · {debug ? item.classify_type : itemCategory(item.classify_type)}
				{:else}
					{t('Web.Items.Unknown')}
				{/if}
			</Dialog.Description>
		</Dialog.Header>
		<div class="flex flex-wrap gap-2">
			<Badge>{t('Web.Items.Stock', { count: itemQuantity(stock) })}</Badge>
			{#if debug && item}
				<Badge variant="secondary">
					{t(item.drop_candidate ? 'Web.Items.Candidate' : 'Web.Items.Excluded')}
				</Badge>
				<Badge variant="outline">
					{t(item.available_in_client ? 'Web.Operators.Available' : 'Web.Operators.Unavailable')}
				</Badge>
			{/if}
		</div>
		<Field.Group>
			<Field.Field>
				<Field.Label for="stock-target">{t('Web.Items.Target')}</Field.Label>
				<Input id="stock-target" type="number" min={0} step={1} bind:value={target} />
				<Field.Description aria-live="polite">
					{t('Web.Items.Need', { count: itemQuantity(need) })}
				</Field.Description>
			</Field.Field>
		</Field.Group>
		{#if item}
			<dl class="grid grid-cols-[auto_minmax(0,1fr)] gap-x-4 gap-y-1.5 break-words">
				{#if debug}
					<dt class="text-muted-foreground">{t('Web.Operators.ClientName')}</dt>
					<dd>{item.client_name}</dd>
					{#each Object.entries(item.labels) as [locale, label] (locale)}
						<dt class="text-muted-foreground">{locale}</dt>
						<dd lang={locale}>{label}</dd>
					{/each}
				{/if}
				<dt class="text-muted-foreground">{t('Web.Items.Formula')}</dt>
				<dd>
					{#each Object.entries(item.formula) as [id, count] (id)}
						{@const ingredient = items.byId.get(id)}
						<p>{ingredient ? itemName(ingredient) : id} × {count}</p>
					{:else}—{/each}
				</dd>
			</dl>
			{#if debug}
				<details class="min-w-0">
					<summary class="cursor-pointer">{t('Web.Operators.Raw')}</summary>
					<pre
						class="mt-2 rounded-md bg-muted p-3 text-xs break-all whitespace-pre-wrap">{JSON.stringify(
							item,
							null,
							2
						)}</pre>
				</details>
			{/if}
		{/if}
	</Dialog.Content>
</Dialog.Root>
