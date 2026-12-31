<script lang="ts">
	import { onMount } from 'svelte';
	import { scans } from '$lib/api/recognition.svelte.js';
	import { Badge } from '$lib/components/ui/badge/index.js';
	import * as Card from '$lib/components/ui/card/index.js';
	import LogRecruitDetail from '$lib/components/tasks/log-recruit-detail.svelte';
	import RecognitionAction from '$lib/components/tools/recognition-action.svelte';
	import RecognitionStatus from '$lib/components/tools/recognition-status.svelte';
	import { getLocale, t } from '$lib/i18n/index.svelte.js';

	let { type }: { type: 'Recruit' | 'OperBox' } = $props();
	const titles = {
		Recruit: 'Recruit.Recognition.Title',
		OperBox: 'OperBox.Title'
	} as const;
	const scan = $derived(scans[type]);
	const snapshot = $derived(scan.snapshot);
	const count = $derived(
		!snapshot ? 0 : 'own_opers' in snapshot ? snapshot.own_opers.length : snapshot.result.length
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
			{#if snapshot?.core_mode === 'stub'}<Badge variant="outline">
					{t('Web.Scan.Stub')}
				</Badge>{/if}
		</Card.Title>
		<Card.Description>
			{#if snapshot?.available && snapshot.synced_at}
				{t('Web.Scan.Synced', {
					time: new Date(snapshot.synced_at).toLocaleString(getLocale()),
					count
				})}
			{:else if snapshot}
				{t('Web.Scan.NoResult')}
			{/if}
		</Card.Description>
	</Card.Header>
	<Card.Content class="flex min-w-0 flex-col gap-3">
		<div class="flex flex-wrap items-center gap-3">
			<RecognitionAction {type} />
			<RecognitionStatus {type} />
		</div>
		{#if snapshot?.core_mode === 'native'}
			<p class="text-sm text-muted-foreground">
				{t(type === 'Recruit' ? 'Web.Scan.RecruitHint' : 'Web.Scan.OperHint')}
			</p>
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
