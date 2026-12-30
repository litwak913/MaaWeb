<script lang="ts">
	import { Badge } from '$lib/components/ui/badge/index.js';
	import { formatClock, t, tm } from '$lib/i18n/index.svelte.js';
	import { cn } from '$lib/utils.js';
	import { usesParamsSummary, type LogEntry, type LogLevel } from '$lib/api/run-log.svelte.js';
	import { formatChainName } from '$lib/tasks/log-format.js';
	import {
		formatSubtask,
		recruitLogResult,
		recruitLogTags,
		stageDropStats
	} from '$lib/tasks/subtask-log.js';
	import ChainBadges from './chain-badges.svelte';
	import LogDetailPopover from './log-detail-popover.svelte';
	import LogDropDetail from './log-drop-detail.svelte';
	import LogRecruitDetail from './log-recruit-detail.svelte';

	let { entry }: { entry: LogEntry } = $props();

	const LEVEL_DOT: Record<LogLevel, string> = {
		info: 'bg-sky-500',
		success: 'bg-emerald-500',
		warning: 'bg-amber-500',
		error: 'bg-destructive'
	};

	const LEVEL_TEXT: Record<LogLevel, string> = {
		info: 'text-foreground',
		success: 'text-emerald-600 dark:text-emerald-400',
		warning: 'text-amber-600 dark:text-amber-400',
		error: 'text-destructive'
	};

	const chainTitle = $derived(
		entry.task_chain
			? t('Web.Log.TaskAction', {
					action: tm(entry.message),
					name: formatChainName(entry.task_chain)
				})
			: tm(entry.message)
	);
	const isRawSubtask = $derived(entry.message.key === 'Web.Log.Kind.core_event');

	function isRecord(value: unknown): value is Record<string, unknown> {
		return typeof value === 'object' && value !== null && !Array.isArray(value);
	}

	function formatParamValue(value: unknown): string {
		if (typeof value === 'string') {
			return value;
		}
		if (typeof value === 'number' || typeof value === 'boolean') {
			return String(value);
		}
		if (Array.isArray(value)) {
			return value
				.map((item) =>
					typeof item === 'object' && item !== null ? JSON.stringify(item) : String(item)
				)
				.join(', ');
		}
		if (typeof value === 'object' && value !== null) {
			return JSON.stringify(value);
		}
		return '';
	}

	const paramsSummary = $derived.by(() => {
		if (!usesParamsSummary(entry.kind)) {
			return '';
		}
		const parts: string[] = [];
		for (const [key, value] of Object.entries(entry.params)) {
			if (value === undefined || value === null || value === '') {
				continue;
			}
			const text = formatParamValue(value);
			if (text.length > 0) {
				parts.push(`${key}: ${text}`);
			}
		}
		return parts.join(' · ');
	});

	const stageDrops = $derived.by(() => {
		const params = entry.params;
		const stage = isRecord(params.stage) ? params.stage : undefined;
		const stageCode = typeof stage?.stageCode === 'string' ? stage.stageCode : '';
		const stats = stageDropStats(params.stats);
		const stars = typeof params.stars === 'number' ? params.stars : undefined;
		const curTimes =
			typeof params.cur_times === 'number' && params.cur_times > 0 ? params.cur_times : undefined;
		const annihilation =
			Array.isArray(params.annihilation_weekly_process) &&
			params.annihilation_weekly_process.length === 2 &&
			typeof params.annihilation_weekly_process[0] === 'number' &&
			typeof params.annihilation_weekly_process[1] === 'number'
				? t('Web.Log.Drop.WeeklyProgress', params.annihilation_weekly_process)
				: undefined;
		return { stageCode, stats, stars, curTimes, annihilation };
	});

	const recruitResult = $derived(recruitLogResult(entry.params));
	const tags = $derived(
		entry.kind === 'recruit_result' ? recruitResult.tags : recruitLogTags(entry)
	);
</script>

{#snippet tagBadges()}
	{#each tags as tag, index (index)}
		<Badge variant="secondary">{tag}</Badge>
	{/each}
{/snippet}

{#if entry.action}
	{#if entry.action === 'extra'}
		<div class="flex items-start gap-2 px-2 py-1 text-xs">
			<span class="shrink-0 font-mono text-muted-foreground tabular-nums">
				{formatClock(entry.at)}
			</span>
			<span class={cn('mt-1.5 size-1.5 shrink-0 rounded-full', LEVEL_DOT[entry.level])}></span>
			<div class="min-w-0 flex-1">
				<div class="wrap-anywhere text-muted-foreground">{chainTitle}</div>
				{#if entry.what}
					<div class="mt-0.5 break-words text-foreground">{entry.what}</div>
				{/if}
				{#if entry.why}
					<div class="break-words text-muted-foreground">{entry.why}</div>
				{/if}
			</div>
		</div>
	{:else}
		<div class="flex items-center gap-2 py-2 text-xs">
			<span class="shrink-0 font-mono text-muted-foreground tabular-nums">
				{formatClock(entry.at)}
			</span>
			<div class="h-px min-w-2 flex-1 bg-border"></div>
			<div
				class={cn(
					'flex min-w-0 flex-wrap items-center justify-center gap-1.5 font-medium',
					LEVEL_TEXT[entry.level]
				)}
			>
				<span class="wrap-anywhere">{chainTitle}</span>
				<ChainBadges duration={entry.duration_ms} error={entry.error_kind} />
			</div>
			<div class="h-px min-w-2 flex-1 bg-border"></div>
		</div>
	{/if}
{:else if entry.kind === 'stage_drops'}
	<div class="flex items-start gap-2 rounded-md bg-muted/20 px-2 py-1.5 ring-1 ring-border/70">
		<span class="shrink-0 font-mono text-xs leading-5 text-muted-foreground tabular-nums">
			{formatClock(entry.at)}
		</span>
		<LogDetailPopover enabled={stageDrops.stats.length > 0} title={t('Web.Log.Drop.Detail')}>
			{#snippet detail()}
				<LogDropDetail stats={stageDrops.stats} />
			{/snippet}
			<span class="flex flex-wrap items-center gap-1.5 text-sm">
				<span class={cn('font-medium', LEVEL_TEXT[entry.level])}>{tm(entry.message)}</span>
				{#if stageDrops.stageCode}
					<Badge variant="secondary" class="h-4 px-1.5 font-mono text-[10px]">
						{stageDrops.stageCode}
					</Badge>
				{/if}
				{#if stageDrops.stars !== undefined && stageDrops.stars > 0}
					<span
						class="text-amber-500"
						aria-label={t('Web.Task.Field.StarLevel', { level: stageDrops.stars })}
					>
						{'★'.repeat(Math.min(6, Math.max(0, Math.floor(stageDrops.stars))))}
					</span>
				{/if}
				{#if stageDrops.curTimes !== undefined}
					<span class="text-xs text-muted-foreground">
						{t('Web.Log.Drop.CurTimes', { count: stageDrops.curTimes })}
					</span>
				{/if}
				{#if stageDrops.annihilation}
					<Badge variant="outline" class="h-4 px-1.5 font-mono text-[10px]">
						{stageDrops.annihilation}
					</Badge>
				{/if}
			</span>
			<span class="mt-1 flex flex-wrap items-center gap-x-3 gap-y-0.5 text-xs">
				{#if stageDrops.stats.length > 0}
					{#each stageDrops.stats as drop, index (index)}
						<span class="wrap-anywhere">
							<span class="text-foreground">{drop.name}</span>
							<span class="text-muted-foreground"> ×{drop.quantity}</span>
							{#if drop.addQuantity > 0}
								<span class="text-emerald-600 dark:text-emerald-400">
									(+{drop.addQuantity})
								</span>
							{/if}
						</span>
					{/each}
				{:else}
					<span class="text-muted-foreground">{t('Asst.Drop.NoDrop')}</span>
				{/if}
			</span>
		</LogDetailPopover>
	</div>
{:else if entry.kind === 'recruit_result'}
	<div
		class={cn(
			'flex items-start gap-2 rounded-md px-2 py-1.5 ring-1',
			recruitResult.rare ? 'bg-emerald-500/5 ring-emerald-500/50' : 'bg-muted/20 ring-border/70'
		)}
	>
		<span class="shrink-0 font-mono text-xs leading-5 text-muted-foreground tabular-nums">
			{formatClock(entry.at)}
		</span>
		<LogDetailPopover enabled={recruitResult.hasDetail} title={t('Web.Log.Recruit.Detail')}>
			{#snippet detail()}
				<LogRecruitDetail groups={recruitResult.groups} />
			{/snippet}
			<span class="flex flex-wrap items-center gap-1.5 text-sm">
				<span
					class={cn(
						'font-medium',
						recruitResult.rare
							? 'font-semibold text-emerald-600 dark:text-emerald-400'
							: LEVEL_TEXT[entry.level]
					)}
				>
					{tm(entry.message)}
				</span>
				{#if recruitResult.level > 0}
					<span
						class={cn(
							'text-xs font-semibold',
							recruitResult.rare ? 'text-amber-500' : 'text-muted-foreground'
						)}
					>
						{t('Web.Task.Field.StarLevel', { level: recruitResult.level })}
					</span>
				{/if}
				{@render tagBadges()}
			</span>
			{#if recruitResult.opers.length > 0}
				<span class="mt-1 flex flex-wrap gap-1 text-xs">
					{#each recruitResult.opers as oper, index (index)}
						<span
							class={cn(
								'rounded px-1.5 py-0.5',
								recruitResult.rare
									? 'bg-emerald-500/10 text-emerald-700 dark:text-emerald-300'
									: 'bg-secondary text-secondary-foreground'
							)}
						>
							{#if oper.name}{oper.name}{/if}
							{#if oper.level}
								<span class="ml-1 opacity-70">
									{t('Web.Task.Field.StarLevel', { level: oper.level })}
								</span>
							{/if}
						</span>
					{/each}
				</span>
			{/if}
		</LogDetailPopover>
	</div>
{:else if isRawSubtask}
	<div class="flex items-start gap-2 px-2 py-1.5">
		<span class="shrink-0 font-mono text-xs leading-5 text-muted-foreground tabular-nums">
			{formatClock(entry.at)}
		</span>
		<span class={cn('mt-1.5 size-1.5 shrink-0 rounded-full', LEVEL_DOT[entry.level])}></span>
		<div class="min-w-0 flex-1">
			<div class={cn('text-sm break-words', LEVEL_TEXT[entry.level])}>
				{entry.what ?? entry.kind}
			</div>
			{#if entry.why}
				<div class="mt-0.5 text-xs break-words text-muted-foreground">{entry.why}</div>
			{/if}
		</div>
	</div>
{:else}
	<div class="flex items-start gap-2 px-2 py-1.5">
		<span class="shrink-0 font-mono text-xs leading-5 text-muted-foreground tabular-nums">
			{formatClock(entry.at)}
		</span>
		<span class={cn('mt-1.5 size-1.5 shrink-0 rounded-full', LEVEL_DOT[entry.level])}></span>
		<div class="min-w-0 flex-1">
			{#if entry.kind === 'copilot_action' && typeof entry.params.doc === 'string' && entry.params.doc}
				<div class="wrap-anywhere whitespace-pre-wrap text-muted-foreground">
					{entry.params.doc}
				</div>
			{/if}
			<div class={cn('text-sm wrap-anywhere', LEVEL_TEXT[entry.level])}>
				{formatSubtask(entry)}
			</div>
			{#if entry.kind === 'copilot_action' && typeof entry.params.elapsed_time === 'number' && entry.params.elapsed_time >= 0}
				<div class="text-xs text-muted-foreground tabular-nums">
					{t('Asst.Copilot.ElapsedTime', [entry.params.elapsed_time])}
				</div>
			{/if}
			{#if tags.length > 0}
				<div class="mt-1 flex flex-wrap gap-1">
					{@render tagBadges()}
				</div>
			{:else if entry.kind === 'recruit_tags_detected' || entry.kind === 'recruit_tags_selected'}
				<div class="text-xs text-muted-foreground">
					{t(
						entry.kind === 'recruit_tags_detected'
							? 'Asst.Recruit.IdentifyTheMistakes'
							: 'Asst.Drop.NoDrop'
					)}
				</div>
			{/if}
			{#if paramsSummary}
				<div class="mt-0.5 text-xs break-words text-muted-foreground">{paramsSummary}</div>
			{/if}
		</div>
	</div>
{/if}
