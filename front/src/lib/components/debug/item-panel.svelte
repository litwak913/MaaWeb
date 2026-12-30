<script lang="ts">
	import { onMount } from 'svelte';
	import { navigate } from 'sv-router/generated';
	import RefreshCwIcon from '@lucide/svelte/icons/refresh-cw';
	import ScanLineIcon from '@lucide/svelte/icons/scan-line';
	import { apiCodeToMessage } from '$lib/api/error-message.js';
	import { itemName, items, matchesItem } from '$lib/api/items.svelte.js';
	import { tasksSession as tasks } from '$lib/api/tasks.svelte.js';
	import type { DepotEvent } from '$lib/api/types.js';
	import { ws } from '$lib/api/ws.svelte.js';
	import ItemIcon from '$lib/components/resources/item-icon.svelte';
	import * as Alert from '$lib/components/ui/alert/index.js';
	import { Badge } from '$lib/components/ui/badge/index.js';
	import { Button } from '$lib/components/ui/button/index.js';
	import * as Card from '$lib/components/ui/card/index.js';
	import * as Dialog from '$lib/components/ui/dialog/index.js';
	import * as Empty from '$lib/components/ui/empty/index.js';
	import * as Field from '$lib/components/ui/field/index.js';
	import { Input } from '$lib/components/ui/input/index.js';
	import * as Select from '$lib/components/ui/select/index.js';
	import { Spinner } from '$lib/components/ui/spinner/index.js';
	import { getLocale, t, tm, type MessageKey } from '$lib/i18n/index.svelte.js';

	const categories: Record<string, MessageKey> = {
		MATERIAL: 'Web.Items.Material',
		NORMAL: 'Web.Items.Normal',
		CONSUME: 'Web.Items.Consume',
		MEMENTO: 'Web.Items.Memento',
		NONE: 'Web.Items.Other'
	};
	const defaults = { category: 'all', drops: 'all', stock: 'all', icon: 'all' };
	const filterKeys = ['category', 'drops', 'stock', 'icon'] as const;
	const pageSize = 48;
	let filters = $state({ ...defaults });
	let query = $state('');
	let page = $state(1);
	let selectedId = $state('');
	let target = $state<number>();
	let list = $state<HTMLDivElement>();
	const selected = $derived(items.byId.get(selectedId));
	const stock = $derived(items.count(selectedId));
	const need = $derived(
		stock !== null && target !== undefined && Number.isSafeInteger(target) && target >= 0
			? Math.max(0, target - stock)
			: null
	);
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
	const depot = $derived(items.depot);
	const event = $derived(items.event);
	const busy = $derived(tasks.running || tasks.linking || tasks.starting || tasks.stopping);
	const choices = $derived({
		category: [
			{ value: 'all', label: t('Web.Items.Categories') },
			...Array.from(new Set(rows.map((row) => row.classify_type)), (value) => ({
				value,
				label: categories[value] ? t(categories[value]) : value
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

	function quantity(count: number | null) {
		return count === null ? '—' : count.toLocaleString(getLocale());
	}

	function changePage(next: number) {
		page = next;
		if (list && list.getBoundingClientRect().top < 0) list.scrollIntoView();
	}

	onMount(() =>
		ws.on('depot', (data) => {
			const update = data as DepotEvent;
			if (update.state === 'saved') {
				if (update.client_type !== items.catalog?.client_type) void items.load();
				else void items.loadDepot();
			}
			if (update.client_type === items.catalog?.client_type) items.event = update;
		})
	);

	$effect(() => {
		if (ws.connection === 'online') void items.load();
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
	<Card.Root size="sm">
		<Card.Header>
			<Card.Title class="flex flex-wrap items-center gap-2">
				{t('Depot.Title')}
				{#if depot?.source === 'stub'}<Badge variant="outline">{t('Web.Items.Stub')}</Badge>{/if}
			</Card.Title>
			<Card.Description>
				{#if depot?.available && depot.synced_at}
					{t('Web.Items.Synced', {
						time: new Date(depot.synced_at).toLocaleString(getLocale()),
						count: Object.keys(depot.items).length
					})}
				{:else}
					{t('Web.Items.NoStock')}
				{/if}
			</Card.Description>
		</Card.Header>
		<Card.Content class="flex flex-wrap items-center gap-3">
			{#if tasks.toolRun && busy}
				<Button variant="destructive" disabled={tasks.stopping} onclick={() => void tasks.stop()}>
					<Spinner aria-hidden="true" data-icon="inline-start" />
					{t(tasks.linking ? 'Web.Tasks.CancelConnecting' : 'Common.Stop')}
				</Button>
			{:else}
				<Button
					disabled={busy || ws.connection !== 'online'}
					onclick={() => {
						items.event = null;
						void tasks.startDepot();
					}}
				>
					<ScanLineIcon data-icon="inline-start" />{t('Web.Items.Scan')}
				</Button>
			{/if}
			{#if tasks.connectionRequired}
				<Button variant="outline" onclick={() => navigate('/settings/connection')}>
					{t('Web.Peep.GoConnection')}
				</Button>
			{/if}
			<span class="text-sm text-muted-foreground" role="status">
				{#if tasks.toolRun && tasks.linking}
					{t('Web.Tasks.Status.Connecting')}
				{:else if event?.state === 'progress'}
					{t('Web.Items.Progress', { count: event.count })}
				{:else if event?.state === 'stopped'}
					{t('Web.Log.ChainStatus.stopped')}
				{:else if event?.state === 'saved'}
					{t('Web.Items.Saved')}
				{:else if depot?.source === 'native'}
					{t('Web.Items.ScanHint')}
				{/if}
			</span>
			{#if items.depotError || event?.state === 'failed'}
				<Alert.Root variant="destructive">
					<Alert.Description>
						{tm(items.depotError ?? apiCodeToMessage(event?.code ?? 'depot_failed'))}
					</Alert.Description>
				</Alert.Root>
			{/if}
		</Card.Content>
	</Card.Root>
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
						onclick={() => {
							selectedId = item.id;
							target = undefined;
						}}
					>
						<ItemIcon {item} class="size-14" />
						<span class="max-w-full truncate">{itemName(item)}</span>
						<span class="max-w-full truncate text-xs text-muted-foreground">{item.id}</span>
						<Badge variant="secondary">
							{t('Web.Items.Stock', { count: quantity(items.count(item.id)) })}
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

<Dialog.Root
	open={!!selected}
	onOpenChange={(open) => {
		if (!open) selectedId = '';
	}}
>
	{#if selected}
		<Dialog.Content class="max-h-[85dvh] overflow-y-auto sm:max-w-md">
			<Dialog.Header>
				<ItemIcon item={selected} class="size-24" />
				<Dialog.Title>{itemName(selected)}</Dialog.Title>
				<Dialog.Description class="break-all">
					{selected.id} · {selected.classify_type}
				</Dialog.Description>
			</Dialog.Header>
			<div class="flex flex-wrap gap-2">
				<Badge>{t('Web.Items.Stock', { count: quantity(stock) })}</Badge>
				<Badge variant="secondary">
					{t(selected.drop_candidate ? 'Web.Items.Candidate' : 'Web.Items.Excluded')}
				</Badge>
				<Badge variant="outline">
					{t(
						selected.available_in_client ? 'Web.Operators.Available' : 'Web.Operators.Unavailable'
					)}
				</Badge>
			</div>
			<Field.Group>
				<Field.Field>
					<Field.Label for="stock-target">{t('Web.Items.Target')}</Field.Label>
					<Input id="stock-target" type="number" min={0} step={1} bind:value={target} />
					<Field.Description aria-live="polite">
						{t('Web.Items.Need', { count: quantity(need) })}
					</Field.Description>
				</Field.Field>
			</Field.Group>
			<dl class="grid grid-cols-[auto_minmax(0,1fr)] gap-x-4 gap-y-1.5 break-words">
				<dt class="text-muted-foreground">{t('Web.Operators.ClientName')}</dt>
				<dd>{selected.client_name}</dd>
				{#each Object.entries(selected.labels) as [locale, label] (locale)}
					<dt class="text-muted-foreground">{locale}</dt>
					<dd lang={locale}>{label}</dd>
				{/each}
				<dt class="text-muted-foreground">{t('Web.Items.Formula')}</dt>
				<dd>
					{#each Object.entries(selected.formula) as [id, count] (id)}
						{@const ingredient = items.byId.get(id)}
						<p>{ingredient ? itemName(ingredient) : id} × {count}</p>
					{:else}—{/each}
				</dd>
			</dl>
			<details class="min-w-0">
				<summary class="cursor-pointer">{t('Web.Operators.Raw')}</summary>
				<pre
					class="mt-2 rounded-md bg-muted p-3 text-xs break-all whitespace-pre-wrap">{JSON.stringify(
						selected,
						null,
						2
					)}</pre>
			</details>
		</Dialog.Content>
	{/if}
</Dialog.Root>
