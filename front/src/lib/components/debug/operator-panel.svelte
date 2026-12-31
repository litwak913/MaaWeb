<script lang="ts">
	import RecognitionPanel from './recognition-panel.svelte';
	import { onMount } from 'svelte';
	import RefreshCwIcon from '@lucide/svelte/icons/refresh-cw';
	import { matchesOperator, operatorName, operators } from '$lib/api/operators.svelte.js';
	import type { Operator } from '$lib/api/types.js';
	import OperatorAvatar from '$lib/components/resources/operator-avatar.svelte';
	import { Badge } from '$lib/components/ui/badge/index.js';
	import { Button } from '$lib/components/ui/button/index.js';
	import * as Dialog from '$lib/components/ui/dialog/index.js';
	import * as Empty from '$lib/components/ui/empty/index.js';
	import * as Field from '$lib/components/ui/field/index.js';
	import { Input } from '$lib/components/ui/input/index.js';
	import * as Select from '$lib/components/ui/select/index.js';
	import { Spinner } from '$lib/components/ui/spinner/index.js';
	import { t, tm, type MessageKey } from '$lib/i18n/index.svelte.js';

	const roles = {
		CASTER: 'Game.Role.Caster',
		MEDIC: 'Game.Role.Medic',
		PIONEER: 'Game.Role.Pioneer',
		SNIPER: 'Game.Role.Sniper',
		SPECIAL: 'Game.Role.Special',
		SUPPORT: 'Game.Role.Support',
		TANK: 'Game.Role.Tank',
		WARRIOR: 'Game.Role.Warrior'
	} satisfies Record<Operator['profession'], MessageKey>;

	const pageSize = 48;
	const filterKeys = ['profession', 'rarity', 'avatar', 'release'] as const;
	const defaults = { profession: 'all', rarity: 'all', avatar: 'all', release: 'all' };
	let filters = $state({ ...defaults });
	let query = $state('');
	let page = $state(1);
	let panel: HTMLDivElement;
	let selectedId = $state('');
	const selected = $derived(operators.byId.get(selectedId));
	const rows = $derived(operators.catalog?.operators ?? []);
	const avatars = $derived(rows.filter((op) => op.has_avatar).length);
	const filtered = $derived(
		rows.filter(
			(op) =>
				(filters.profession === 'all' || filters.profession === op.profession) &&
				(filters.rarity === 'all' || Number(filters.rarity) === op.rarity) &&
				(filters.avatar === 'all' || (filters.avatar === 'yes') === op.has_avatar) &&
				(filters.release === 'all' || (filters.release === 'yes') === op.available_in_client) &&
				matchesOperator(op, query)
		)
	);
	const pageCount = $derived(Math.max(1, Math.ceil(filtered.length / pageSize)));
	const currentPage = $derived(Math.min(page, pageCount));
	const visible = $derived(filtered.slice((currentPage - 1) * pageSize, currentPage * pageSize));
	const choices = $derived({
		profession: [
			{ value: 'all', label: t('Web.Operators.AllRoles') },
			...Object.entries(roles).map(([value, key]) => ({ value, label: t(key) }))
		],
		rarity: [
			{ value: 'all', label: t('Web.Operators.AllRarities') },
			...[6, 5, 4, 3, 2, 1].map((n) => ({ value: String(n), label: `★ ${n}` }))
		],
		avatar: [
			{ value: 'all', label: t('Web.Operators.AllAvatars') },
			{ value: 'yes', label: t('Web.Operators.HasAvatar') },
			{ value: 'no', label: t('Web.Operators.MissingAvatar') }
		],
		release: [
			{ value: 'all', label: t('Web.Operators.AllAvailability') },
			{ value: 'yes', label: t('Web.Operators.Available') },
			{ value: 'no', label: t('Web.Operators.Unavailable') }
		]
	});

	function reset() {
		query = '';
		filters = { ...defaults };
		page = 1;
	}

	function changePage(next: number) {
		page = next;
		if (panel.getBoundingClientRect().top < 0) panel.scrollIntoView();
	}

	onMount(() => {
		void operators.load();
	});
</script>

{#snippet pagination()}
	{#if pageCount > 1}
		<div class="ml-auto flex items-center gap-3">
			<Button
				variant="outline"
				size="sm"
				disabled={currentPage === 1}
				onclick={() => changePage(currentPage - 1)}
			>
				{t('Web.Operators.Previous')}
			</Button>
			<span class="tabular-nums">{currentPage} / {pageCount}</span>
			<Button
				variant="outline"
				size="sm"
				disabled={currentPage === pageCount}
				onclick={() => changePage(currentPage + 1)}
			>
				{t('Web.Operators.Next')}
			</Button>
		</div>
	{/if}
{/snippet}

<div bind:this={panel} class="flex min-w-0 flex-col gap-4">
	<header class="flex flex-wrap items-center gap-2">
		<h1 class="text-lg font-semibold">{t('Web.Operators.Title')}</h1>
		{#if operators.catalog}
			<Badge variant="secondary">{operators.catalog.client_type}</Badge>
		{/if}
		{#if operators.catalog?.available}
			<span
				class="order-last w-full text-sm text-muted-foreground tabular-nums md:order-none md:w-auto"
			>
				{t('Web.Operators.Summary', {
					total: rows.length,
					avatars,
					missing: rows.length - avatars
				})}
			</span>
		{/if}
		<Button
			class="ml-auto"
			variant="outline"
			size="sm"
			disabled={operators.loading}
			onclick={() => void operators.load()}
		>
			{#if operators.loading}
				<Spinner data-icon="inline-start" />
			{:else}
				<RefreshCwIcon data-icon="inline-start" />
			{/if}
			{t('Web.Operators.Refresh')}
		</Button>
	</header>
	<RecognitionPanel type="OperBox" />

	{#if operators.loading}
		<p role="status" class="text-muted-foreground">{t('Web.Tasks.Loading')}</p>
	{:else if !operators.catalog?.available}
		<Empty.Root>
			<Empty.Header>
				<Empty.Title>{t('Web.Operators.NoData')}</Empty.Title>
				<Empty.Description>
					{operators.error ? tm(operators.error) : t('Web.Operators.CheckFiles')}
				</Empty.Description>
			</Empty.Header>
		</Empty.Root>
	{:else}
		<Field.Group
			class="grid grid-cols-2 gap-2 sm:grid-cols-4 lg:grid-cols-[minmax(14rem,1fr)_repeat(4,10rem)]"
		>
			<Field.Field class="col-span-full lg:col-span-1">
				<Input
					type="search"
					placeholder={t('Web.Operators.Search')}
					aria-label={t('Web.Operators.Search')}
					bind:value={query}
					oninput={() => (page = 1)}
				/>
			</Field.Field>
			{#each filterKeys as key (key)}
				{@const items = choices[key]}
				<Field.Field class="min-w-0">
					<Select.Root
						type="single"
						{items}
						value={filters[key]}
						allowDeselect={false}
						onValueChange={(next: string) => {
							filters[key] = next;
							page = 1;
						}}
					>
						<Select.Trigger aria-label={items[0].label} class="w-full min-w-0">
							<Select.Value />
						</Select.Trigger>
						<Select.Content>
							<Select.Group>
								{#each items as item (item.value)}
									<Select.Item {...item}>{item.label}</Select.Item>
								{/each}
							</Select.Group>
						</Select.Content>
					</Select.Root>
				</Field.Field>
			{/each}
		</Field.Group>
		<div class="flex flex-wrap items-center gap-2">
			<span class="text-muted-foreground tabular-nums" aria-live="polite">
				{t('Web.Operators.Results', { count: filtered.length })}
			</span>
			<Button variant="ghost" size="sm" onclick={reset}>{t('Web.Operators.Reset')}</Button>
			{@render pagination()}
		</div>
		{#if visible.length}
			<div class="grid grid-cols-2 gap-2 sm:grid-cols-3 lg:grid-cols-4 xl:grid-cols-6">
				{#each visible as op (op.id)}
					<Button
						variant="outline"
						class="h-auto min-w-0 flex-col gap-1 py-3"
						title={op.id}
						aria-haspopup="dialog"
						onclick={() => (selectedId = op.id)}
					>
						<OperatorAvatar operator={op} class="size-14" />
						<span class="max-w-full truncate">{operatorName(op)}</span>
						<span class="text-xs text-muted-foreground">
							★ {op.rarity} · {t(roles[op.profession])}
						</span>
						{#if !op.has_avatar}
							<Badge variant="outline">{t('Web.Operators.MissingAvatar')}</Badge>
						{/if}
						{#if !op.available_in_client}
							<Badge variant="secondary">{t('Web.Operators.Unavailable')}</Badge>
						{/if}
					</Button>
				{/each}
			</div>
			{@render pagination()}
		{:else}
			<Empty.Root>
				<Empty.Header><Empty.Title>{t('Web.Operators.NoResults')}</Empty.Title></Empty.Header>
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
				<OperatorAvatar operator={selected} class="size-24" />
				<Dialog.Title>{operatorName(selected)}</Dialog.Title>
				<Dialog.Description>
					{selected.id} · ★ {selected.rarity} · {t(roles[selected.profession])}
				</Dialog.Description>
			</Dialog.Header>
			<div class="flex flex-wrap gap-2">
				<Badge variant="secondary">
					{t(
						selected.available_in_client ? 'Web.Operators.Available' : 'Web.Operators.Unavailable'
					)}
				</Badge>
				<Badge variant="outline">
					{t(selected.has_avatar ? 'Web.Operators.HasAvatar' : 'Web.Operators.MissingAvatar')}
				</Badge>
			</div>
			<dl class="grid grid-cols-[auto_minmax(0,1fr)] gap-x-4 gap-y-1.5 break-words">
				<dt class="text-muted-foreground">{t('Web.Operators.BaseId')}</dt>
				<dd>{selected.canonical_id}</dd>
				<dt class="text-muted-foreground">{t('Web.Operators.Branch')}</dt>
				<dd>{selected.sub_profession || '—'}</dd>
				<dt class="text-muted-foreground">{t('Web.Operators.Position')}</dt>
				<dd>{selected.position || '—'}</dd>
				<dt class="text-muted-foreground">{t('Web.Operators.ClientName')}</dt>
				<dd>{selected.client_name}</dd>
				{#each Object.entries(selected.labels) as [locale, label] (locale)}
					<dt class="text-muted-foreground">{locale}</dt>
					<dd lang={locale}>{label}</dd>
				{/each}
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
