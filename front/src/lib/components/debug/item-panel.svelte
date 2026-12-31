<script lang="ts">
	import { onMount } from 'svelte';
	import { navigate } from 'sv-router/generated';
	import ItemDetail from '$lib/components/resources/item-detail.svelte';
	import RefreshCwIcon from '@lucide/svelte/icons/refresh-cw';
	import {
		itemName,
		itemCategory,
		itemQuantity,
		items,
		matchesItem
	} from '$lib/api/items.svelte.js';
	import { ws } from '$lib/api/ws.svelte.js';
	import ItemIcon from '$lib/components/resources/item-icon.svelte';
	import { Badge } from '$lib/components/ui/badge/index.js';
	import { Button } from '$lib/components/ui/button/index.js';
	import * as Alert from '$lib/components/ui/alert/index.js';
	import * as Empty from '$lib/components/ui/empty/index.js';
	import * as Field from '$lib/components/ui/field/index.js';
	import { Input } from '$lib/components/ui/input/index.js';
	import * as Select from '$lib/components/ui/select/index.js';
	import { Spinner } from '$lib/components/ui/spinner/index.js';
	import { getLocale, t, tm } from '$lib/i18n/index.svelte.js';

	const defaults = { category: 'all', drops: 'all', stock: 'all', icon: 'all' };
	const filterKeys = ['category', 'drops', 'stock', 'icon'] as const;
	const pageSize = 48;
	let filters = $state({ ...defaults });
	let query = $state('');
	let page = $state(1);
	let selectedId = $state('');
	let list = $state<HTMLDivElement>();
	const selected = $derived(items.byId.get(selectedId));
	const rows = $derived(items.catalog?.items ?? []);
	const filtered = $derived(
		rows.filter(
			(item) =>
				(filters.category === 'all' || filters.category === item.classify_type) &&
				(filters.drops === 'all' || (filters.drops === 'yes') === item.drop_candidate) &&
				(filters.icon === 'all' || (filters.icon === 'yes') === item.has_icon) &&
				(filters.stock === 'all' ||
					(filters.stock === 'yes'
						? (items.count(item.id) ?? 0) > 0
						: items.count(item.id) === 0)) &&
				matchesItem(item, query)
		)
	);
	const pages = $derived(Math.max(1, Math.ceil(filtered.length / pageSize)));
	const current = $derived(Math.min(page, pages));
	const visible = $derived(filtered.slice((current - 1) * pageSize, current * pageSize));
	const choices = $derived({
		category: [
			{ value: 'all', label: t('Web.Items.Categories') },
			...Array.from(new Set(rows.map((row) => row.classify_type)), (value) => ({
				value,
				label: itemCategory(value)
			}))
		],
		drops: [
			{ value: 'all', label: t('Web.Items.AllDrops') },
			{ value: 'yes', label: t('Web.Items.Candidate') },
			{ value: 'no', label: t('Web.Items.Excluded') }
		],
		stock: [
			{ value: 'all', label: t('Web.Items.AllStock') },
			{ value: 'yes', label: t('Web.Items.InStock') },
			{ value: 'no', label: t('Web.Items.OutOfStock') }
		],
		icon: [
			{ value: 'all', label: t('Web.Items.AllIcons') },
			{ value: 'yes', label: t('Web.Items.HasIcon') },
			{ value: 'no', label: t('Web.Items.MissingIcon') }
		]
	});

	function changePage(next: number) {
		page = next;
		if (list && list.getBoundingClientRect().top < 0) list.scrollIntoView();
	}

	onMount(() => {
		void items.loadDepot();
	});

	$effect(() => {
		if (ws.connection === 'online') void items.loadCatalog();
	});
</script>

{#snippet pagination()}
	{#if pages > 1}
		<div class="ml-auto flex items-center gap-3">
			<Button
				variant="outline"
				size="sm"
				disabled={current === 1}
				onclick={() => changePage(current - 1)}
			>
				{t('Web.Operators.Previous')}
			</Button>
			<span class="tabular-nums">{current} / {pages}</span>
			<Button
				variant="outline"
				size="sm"
				disabled={current === pages}
				onclick={() => changePage(current + 1)}
			>
				{t('Web.Operators.Next')}
			</Button>
		</div>
	{/if}
{/snippet}

<div class="flex min-w-0 flex-col gap-4">
	<header class="flex flex-wrap items-center gap-2">
		<h1 class="text-lg font-semibold">{t('Web.Items.Title')}</h1>
		{#if items.catalog}<Badge variant="secondary">{items.catalog.client_type}</Badge>{/if}
		{#if items.catalog?.available}
			<span
				class="order-last w-full text-sm text-muted-foreground tabular-nums lg:order-none lg:w-auto"
			>
				{t('Web.Items.Summary', {
					total: rows.length,
					icons: rows.filter((i) => i.has_icon).length,
					drops: rows.filter((i) => i.drop_candidate).length
				})}
			</span>
		{/if}
		<Button
			class="ml-auto"
			variant="outline"
			size="sm"
			disabled={items.loading}
			onclick={() => void items.load()}
		>
			{#if items.loading}<Spinner
					aria-hidden="true"
					data-icon="inline-start"
				/>{:else}<RefreshCwIcon data-icon="inline-start" />{/if}
			{t('Web.Operators.Refresh')}
		</Button>
	</header>
	<div class="flex flex-wrap items-center gap-2">
		<Button variant="outline" size="sm" onclick={() => navigate('/tools/depot')}>
			{t('Depot.Title')}
		</Button>
		{#if items.depot?.source === 'stub'}<Badge variant="outline">{t('Web.Items.Stub')}</Badge>{/if}
		{#if items.depotError}
			<Alert.Root variant="destructive">
				<Alert.Description>{tm(items.depotError)}</Alert.Description>
			</Alert.Root>
		{:else if items.depot && items.depot.client_type === items.catalog?.client_type}
			<span class="text-muted-foreground">
				{items.depot.available && items.depot.synced_at
					? t('Web.Items.Synced', {
							time: new Date(items.depot.synced_at).toLocaleString(getLocale()),
							count: Object.keys(items.depot.items).length
						})
					: t('Web.Items.NoStock')}
			</span>
		{/if}
	</div>
	{#if items.loading}
		<p role="status">{t('Web.Tasks.Loading')}</p>
	{:else if !items.catalog?.available}
		<Empty.Root>
			<Empty.Header>
				<Empty.Title>{t('Web.Items.NoData')}</Empty.Title>
				<Empty.Description>
					{items.error ? tm(items.error) : t('Web.Items.CheckFiles')}
				</Empty.Description>
			</Empty.Header>
		</Empty.Root>
	{:else}
		<Field.Group
			class="grid grid-cols-2 gap-2 sm:grid-cols-4 xl:grid-cols-[minmax(14rem,1fr)_repeat(4,10rem)]"
		>
			<Field.Field class="col-span-full xl:col-span-1">
				<Input
					type="search"
					placeholder={t('Web.Items.Search')}
					aria-label={t('Web.Items.Search')}
					bind:value={query}
					oninput={() => (page = 1)}
				/>
			</Field.Field>
			{#each filterKeys as key (key)}
				{@const options = choices[key]}
				<Field.Field class="min-w-0">
					<Select.Root
						type="single"
						items={options}
						value={filters[key]}
						allowDeselect={false}
						onValueChange={(value: string) => {
							filters[key] = value;
							page = 1;
						}}
					>
						<Select.Trigger aria-label={options[0].label} class="w-full min-w-0">
							<Select.Value />
						</Select.Trigger>
						<Select.Content>
							<Select.Group>
								{#each options as option (option.value)}<Select.Item {...option}>
										{option.label}
									</Select.Item>{/each}
							</Select.Group>
						</Select.Content>
					</Select.Root>
				</Field.Field>
			{/each}
		</Field.Group>
		<div bind:this={list} class="flex flex-wrap items-center gap-2">
			<span class="text-muted-foreground tabular-nums" aria-live="polite">
				{t('Web.Operators.Results', { count: filtered.length })}
			</span>
			<Button
				variant="ghost"
				size="sm"
				onclick={() => {
					filters = { ...defaults };
					query = '';
					page = 1;
				}}
			>
				{t('Web.Operators.Reset')}
			</Button>
			{@render pagination()}
		</div>
		{#if visible.length}
			<div class="grid grid-cols-2 gap-2 sm:grid-cols-3 lg:grid-cols-4 xl:grid-cols-6">
				{#each visible as item (item.id)}
					<Button
						variant="outline"
						class="h-auto min-w-0 flex-col gap-1 py-3"
						title={item.id}
						aria-haspopup="dialog"
						onclick={() => (selectedId = item.id)}
					>
						<ItemIcon {item} class="size-14" />
						<span class="max-w-full truncate">{itemName(item)}</span>
						<span class="max-w-full truncate text-xs text-muted-foreground">{item.id}</span>
						<Badge variant="secondary">
							{t('Web.Items.Stock', { count: itemQuantity(items.count(item.id)) })}
						</Badge>
					</Button>
				{/each}
			</div>
			{@render pagination()}
		{:else}
			<Empty.Root>
				<Empty.Header><Empty.Title>{t('Web.Items.NoResults')}</Empty.Title></Empty.Header>
			</Empty.Root>
		{/if}
	{/if}
</div>

{#if selected}
	<ItemDetail
		id={selected.id}
		item={selected}
		stock={items.count(selected.id)}
		debug
		onclose={() => (selectedId = '')}
	/>
{/if}
