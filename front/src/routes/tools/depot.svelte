<script lang="ts">
	import { onMount } from 'svelte';
	import PackageOpenIcon from '@lucide/svelte/icons/package-open';
	import { itemQuantity, items, matchesItem } from '$lib/api/items.svelte.js';
	import { ws } from '$lib/api/ws.svelte.js';
	import ItemDetail from '$lib/components/resources/item-detail.svelte';
	import ItemIcon from '$lib/components/resources/item-icon.svelte';
	import DepotExport from '$lib/components/tools/depot-export.svelte';
	import RecognitionAction from '$lib/components/tools/recognition-action.svelte';
	import RecognitionStatus from '$lib/components/tools/recognition-status.svelte';
	import * as Alert from '$lib/components/ui/alert/index.js';
	import { Badge } from '$lib/components/ui/badge/index.js';
	import { Button } from '$lib/components/ui/button/index.js';
	import * as Empty from '$lib/components/ui/empty/index.js';
	import { Input } from '$lib/components/ui/input/index.js';
	import { Spinner } from '$lib/components/ui/spinner/index.js';
	import { gameClientName } from '$lib/game-clients.js';
	import { getLocale, t, tm } from '$lib/i18n/index.svelte.js';
	import { depotRows } from '$lib/tools/depot.js';

	let query = $state('');
	let selectedId = $state('');
	let list: HTMLDivElement;
	const snapshot = $derived(items.depot);
	const catalogReady = $derived(
		items.catalog?.available && items.catalog.client_type === snapshot?.client_type
	);
	const rows = $derived(depotRows(snapshot, catalogReady ? items.byId : undefined));
	const filtered = $derived(
		rows.filter(({ item, id }) =>
			item ? matchesItem(item, query) : id.toLowerCase().includes(query.trim().toLowerCase())
		)
	);
	const selected = $derived(rows.find((row) => row.id === selectedId));

	onMount(() => {
		void items.loadDepot();
	});
	$effect(() => {
		if (ws.connection === 'online') void items.loadCatalog();
	});
</script>

<div class="mx-auto flex min-h-0 w-full max-w-3xl flex-1 flex-col gap-3">
	<header class="flex flex-col items-center gap-2 text-center">
		{#if snapshot}
			<div class="flex flex-wrap items-center justify-center gap-2">
				<Badge variant="secondary">{gameClientName(snapshot.client_type)}</Badge>
				{#if snapshot.source === 'stub'}
					<Badge variant="outline">{t('Web.Items.Stub')}</Badge>
				{/if}
				{#if snapshot.available && snapshot.synced_at}
					<span class="tabular-nums">
						{t('Web.Items.Synced', {
							time: new Date(snapshot.synced_at).toLocaleString(getLocale()),
							count: rows.length
						})}
					</span>
				{/if}
			</div>
			{#if snapshot.source === 'native'}
				<p class="text-muted-foreground">{t('Web.Items.ScanHint')}</p>
			{/if}
		{/if}
		<RecognitionStatus type="Depot" />
		{#if items.depotError || (snapshot && !items.loading && !catalogReady)}
			<div class="flex w-full items-center justify-center gap-2">
				{#if !items.depotError}
					<Alert.Root>
						<Alert.Description>
							{items.error ? tm(items.error) : t('Web.Items.NoData')}
						</Alert.Description>
					</Alert.Root>
				{/if}
				<Button variant="outline" size="sm" onclick={() => items.load()}>
					{t('Web.Operators.Refresh')}
				</Button>
			</div>
		{/if}
		{#if rows.length}
			<Input
				type="search"
				class="max-w-sm"
				placeholder={t('Web.Items.Search')}
				aria-label={t('Web.Items.Search')}
				bind:value={query}
				oninput={() => (list.scrollTop = 0)}
			/>
		{/if}
	</header>

	<div bind:this={list} class="h-0 min-h-36 flex-auto overflow-y-auto p-1">
		{#if !snapshot && !items.depotError}
			<div class="flex h-full items-center justify-center gap-2" role="status">
				<Spinner />{t('Web.Tasks.Loading')}
			</div>
		{:else if filtered.length}
			<div
				class="mx-auto grid grid-cols-[repeat(auto-fit,minmax(min(100%,8rem),1fr))] gap-2"
				style:max-width={`${Math.min(filtered.length, 5) * 9.6}rem`}
			>
				{#each filtered as row (row.id)}
					<Button
						variant="outline"
						class="h-auto min-w-0 flex-col gap-1 py-2"
						title={row.id}
						aria-haspopup="dialog"
						onclick={() => (selectedId = row.id)}
					>
						<ItemIcon item={row.item} lazy class="size-12.5" />
						<span class="max-w-full text-center text-xs wrap-anywhere whitespace-normal">
							{row.name}
						</span>
						<strong class="tabular-nums">{itemQuantity(row.count)}</strong>
					</Button>
				{/each}
			</div>
		{:else if !items.depotError}
			<Empty.Root class="h-full">
				<Empty.Header>
					<Empty.Media variant="icon"><PackageOpenIcon /></Empty.Media>
					<Empty.Title>{t(rows.length ? 'Web.Items.NoResults' : 'Depot.Title')}</Empty.Title>
					{#if !rows.length}<Empty.Description>{t('Web.Items.NoStock')}</Empty.Description>{/if}
				</Empty.Header>
			</Empty.Root>
		{/if}
	</div>

	<footer class="flex flex-wrap items-stretch justify-center gap-3">
		<DepotExport {rows} />
		<RecognitionAction type="Depot" class="h-auto min-h-10 w-48" />
	</footer>
</div>

{#if selected}
	<ItemDetail
		id={selected.id}
		item={selected.item}
		stock={selected.count}
		onclose={() => (selectedId = '')}
	/>
{/if}
