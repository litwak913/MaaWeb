<script lang="ts">
	import { onMount } from 'svelte';
	import { navigate } from 'sv-router/generated';
	import ScanLineIcon from '@lucide/svelte/icons/scan-line';
	import { apiCodeToMessage } from '$lib/api/error-message.js';
	import { scans } from '$lib/api/recognition.svelte.js';
	import { tasksSession as tasks } from '$lib/api/tasks.svelte.js';
	import type { RecognitionType } from '$lib/api/types.js';
	import { ws } from '$lib/api/ws.svelte.js';
	import * as Alert from '$lib/components/ui/alert/index.js';
	import { Badge } from '$lib/components/ui/badge/index.js';
	import { Button } from '$lib/components/ui/button/index.js';
	import * as Card from '$lib/components/ui/card/index.js';
	import { Spinner } from '$lib/components/ui/spinner/index.js';
	import LogRecruitDetail from '$lib/components/tasks/log-recruit-detail.svelte';
	import { getLocale, t, tm } from '$lib/i18n/index.svelte.js';

	let { type }: { type: RecognitionType } = $props();
	const titles = {
		Recruit: 'Recruit.Recognition.Title',
		OperBox: 'OperBox.Title',
		Depot: 'Depot.Title'
	} as const;
	const scan = $derived(scans[type]);
	const snapshot = $derived(scan.snapshot);
	const event = $derived(scan.event);
	const mode = $derived(
		snapshot && ('core_mode' in snapshot ? snapshot.core_mode : snapshot.source)
	);
	const busy = $derived(
		tasks.running || tasks.linking || tasks.starting || tasks.stopping || tasks.disconnecting
	);
	const active = $derived(tasks.toolRun && tasks.toolType === type && busy);
	const count = $derived(
		!snapshot
			? 0
			: 'items' in snapshot
				? Object.keys(snapshot.items).length
				: 'own_opers' in snapshot
					? snapshot.own_opers.length
					: snapshot.result.length
	);
	onMount(() => {
		void scan.load();
	});
</script>

<Card.Root size="sm">
	<Card.Header>
		<Card.Title class="flex flex-wrap items-center gap-2">
			{t(titles[type])}
			{#if snapshot}<Badge variant="secondary">{snapshot.client_type}</Badge>{/if}
			{#if mode === 'stub'}<Badge variant="outline">
					{t(type === 'Depot' ? 'Web.Items.Stub' : 'Web.Scan.Stub')}
				</Badge>{/if}
		</Card.Title>
		<Card.Description>
			{#if snapshot?.available && snapshot.synced_at}
				{t(type === 'Depot' ? 'Web.Items.Synced' : 'Web.Scan.Synced', {
					time: new Date(snapshot.synced_at).toLocaleString(getLocale()),
					count
				})}
			{:else if snapshot}
				{t(type === 'Depot' ? 'Web.Items.NoStock' : 'Web.Scan.NoResult')}
			{/if}
		</Card.Description>
	</Card.Header>
	<Card.Content class="flex min-w-0 flex-col gap-3">
		<div class="flex flex-wrap items-center gap-3">
			{#if active}
				<Button
					variant="destructive"
					disabled={tasks.stopping || ws.connection !== 'online'}
					onclick={() => void tasks.stop()}
				>
					<Spinner aria-hidden="true" data-icon="inline-start" />
					{t(tasks.linking ? 'Web.Tasks.CancelConnecting' : 'Common.Stop')}
				</Button>
			{:else}
				<Button
					disabled={busy || ws.connection !== 'online'}
					onclick={() => {
						scan.begin(null);
						void tasks.startRecognition(type);
					}}
				>
					<ScanLineIcon data-icon="inline-start" />{t(
						type === 'Depot' ? 'Web.Items.Scan' : 'Web.Scan.Start'
					)}
				</Button>
			{/if}
			{#if tasks.connectionRequired}
				<Button variant="outline" onclick={() => navigate('/settings/connection')}>
					{t('Web.Peep.GoConnection')}
				</Button>
			{/if}
			<span class="text-sm text-muted-foreground" role="status">
				{#if active && tasks.linking}
					{t('Web.Tasks.Status.Connecting')}
				{:else if event?.state === 'progress'}
					{t(type === 'Depot' ? 'Web.Items.Progress' : 'Web.Scan.Progress', { count: event.count })}
				{:else if event?.state === 'stopped'}
					{t('Web.Log.ChainStatus.stopped')}
				{:else if event?.state === 'saved'}
					{t(type === 'Depot' ? 'Web.Items.Saved' : 'Web.Scan.Saved')}
				{:else if active}
					{t('Web.Tasks.Status.Running')}
				{/if}
			</span>
		</div>
		{#if mode === 'native'}
			<p class="text-sm text-muted-foreground">
				{t(
					type === 'Depot'
						? 'Web.Items.ScanHint'
						: type === 'Recruit'
							? 'Web.Scan.RecruitHint'
							: 'Web.Scan.OperHint'
				)}
			</p>
		{/if}
		{#if scan.error || event?.state === 'failed'}
			<Alert.Root variant="destructive">
				<Alert.Description>
					{tm(scan.error ?? apiCodeToMessage(event?.code ?? `${scan.name}_failed`))}
				</Alert.Description>
			</Alert.Root>
		{/if}
		{#if snapshot?.available && 'result' in snapshot}
			<div class="flex flex-wrap items-center gap-2">
				<Badge>{t('Web.Task.Field.StarLevel', { level: snapshot.level })}</Badge>
				{#each snapshot.tags as tag, i (i)}<Badge variant="secondary">{tag}</Badge>{/each}
			</div>
			<LogRecruitDetail groups={snapshot.result} />
		{:else if snapshot?.available && 'own_opers' in snapshot}
			<ul
				class="grid max-h-72 grid-cols-[repeat(auto-fit,minmax(min(100%,15rem),1fr))] gap-2 overflow-y-auto text-sm"
			>
				{#each snapshot.own_opers as op, i (i)}
					<li class="flex min-w-0 flex-col rounded-md border p-2">
						<span class="truncate">
							{op.name} · {t('Web.Task.Field.StarLevel', { level: op.rarity })}
						</span>
						<span class="text-muted-foreground">
							{t('Web.Scan.Attributes', {
								elite: op.elite,
								level: op.level,
								potential: op.potential
							})}
						</span>
						<code class="truncate text-xs">{op.id}</code>
					</li>
				{/each}
			</ul>
		{/if}
	</Card.Content>
</Card.Root>
