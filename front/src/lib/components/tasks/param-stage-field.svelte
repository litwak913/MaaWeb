<script lang="ts">
	import * as Field from '$lib/components/ui/field';
	import * as Select from '$lib/components/ui/select';
	import { Input } from '$lib/components/ui/input';
	import { Button } from '$lib/components/ui/button';
	import { Badge } from '$lib/components/ui/badge';
	import GripVertical from '@lucide/svelte/icons/grip-vertical';
	import ChevronUp from '@lucide/svelte/icons/chevron-up';
	import ChevronDown from '@lucide/svelte/icons/chevron-down';
	import X from '@lucide/svelte/icons/x';
	import Plus from '@lucide/svelte/icons/plus';
	import Refresh from '@lucide/svelte/icons/refresh-cw';
	import { t, type MessageKey } from '$lib/i18n/index.svelte.js';
	import { stages } from '$lib/api/stages.svelte.js';
	import type { TaskEntry } from '$lib/api/types.js';
	import { annihilations, planFor, setPlan } from '$lib/tasks/fight-params.js';

	let { entry, disabled }: { entry: TaskEntry; disabled: boolean } = $props();
	const gui = $derived(entry.gui?.fight ?? {});
	const catalog = $derived(stages.catalog);
	const plan = $derived(planFor(entry));
	const optional = $derived(gui.use_optional_stage);
	const groups = {
		main: 'Web.Task.Stage.Group.Main',
		resource: 'Web.Task.Stage.Group.Resource',
		chip: 'Web.Fight.Chip',
		annihilation: 'Web.Task.Stage.Group.Annihilation',
		side_story: 'Web.Fight.Activity'
	} as const;
	const statusKeys = {
		open: 'Web.Fight.Open',
		closed_today: 'Web.Fight.Closed',
		upcoming: 'Web.Fight.Upcoming',
		expired: 'Web.Fight.Expired'
	} as const;
	const rows = $derived(
		(catalog?.stages ?? []).filter(
			(row) => !row.hidden && (!gui.hide_unavailable_stage || row.status === 'open')
		)
	);
	const options = $derived(
		rows.map((row) => ({
			value: 's:' + row.value,
			label: label(row.value) + ' · ' + t(statusKeys[row.status]),
			group: row.group
		}))
	);
	const current = $derived(t('TaskQueue.Stage.Label.Default'));
	let dragging = $state<number | null>(null);

	function remaining(expiry: number) {
		const hours = Math.ceil((expiry - (catalog?.now ?? 0)) / 3600000);
		return hours > 48
			? t('Web.Fight.Days', { days: Math.ceil(hours / 24) })
			: t('Web.Fight.Remaining', { hours });
	}
	function label(value: string) {
		if (!value) return current;
		const kill = annihilations().find(
			(option) =>
				option.value ===
				(value === 'Annihilation' && gui.use_custom_annihilation
					? (gui.annihilation_stage ?? value)
					: value)
		);
		if (kill) return kill.label;
		const row = catalog?.stages.find((row) => row.value === value);
		if (!row) return value;
		const name = row.label_key ? t(row.label_key as MessageKey) : row.display;
		return name === value ? value : value + ' · ' + name;
	}
	function choose(i: number, value: string) {
		if (disabled) return;
		const next = [...plan];
		next[i] = value;
		setPlan(entry, next);
	}
	function move(from: number, to: number) {
		if (disabled || from === to || to < 0 || to >= plan.length) return;
		const next = [...plan];
		next.splice(to, 0, ...next.splice(from, 1));
		setPlan(entry, next);
	}
	function resolve(value: string) {
		if (!value) return '';
		const row = stages.match(value);
		if (!row) return /^(?:[a-z]{2}-\d{1,2}|SSReopen-[a-z]{2})$/i.test(value) ? null : value;
		if (row.status === 'open')
			return row.value.toUpperCase() === value.toUpperCase() ? row.value : value;
		return row.status === 'expired' && !gui.is_stage_manually && gui.stage_reset_mode === 'current'
			? ''
			: null;
	}
	const chosen = $derived(plan.map(resolve).findIndex((v) => v !== null));
	const weeklySkip = $derived(
		gui.use_weekly_schedule &&
			catalog &&
			gui.weekly_schedule &&
			!gui.weekly_schedule.includes(catalog.day_of_week)
	);
	const permanent = $derived.by(() => {
		if (chosen < 0 || chosen >= plan.length - 1) return false;
		const row = stages.match(plan[chosen]);
		return !plan[chosen] || (row && !row.activity_id && !row.open_days.length);
	});
	const tips = $derived(
		catalog?.stages.filter(
			(row) => row.status === 'open' && (row.group === 'resource' || row.group === 'chip')
		) ?? []
	);
	const events = $derived(
		catalog
			? [
					...catalog.activities,
					...(catalog.resource_collection
						? [{ ...catalog.resource_collection, stage_name: catalog.resource_collection.tip }]
						: [])
				].filter((event) => event.status === 'open')
			: []
	);
</script>

<Field.FieldSet class="min-w-0 gap-2">
	<div class="flex flex-wrap items-center justify-between gap-2">
		<Field.FieldTitle>
			{t(optional ? 'TaskQueue.Fight.CandidateStages' : 'TaskQueue.Fight.StageSelect')}
		</Field.FieldTitle>
		{#if optional}<Button
				variant="outline"
				size="sm"
				{disabled}
				onclick={() => setPlan(entry, [...plan, ''])}
			>
				<Plus data-icon="inline-start" />{t('TaskQueue.Fight.AddCandidateStage')}
			</Button>{/if}
	</div>
	{#each plan as value, i (i)}
		{@const row = stages.match(value)}
		{@const description = label(value) + (row ? ' · ' + t(statusKeys[row.status]) : '')}
		<Field.Field
			orientation="horizontal"
			class="min-w-0 flex-wrap gap-1"
			data-disabled={disabled}
			ondragover={(e: DragEvent) => {
				if (dragging !== null) e.preventDefault();
			}}
			ondrop={(e: DragEvent) => {
				if (dragging !== null) {
					e.preventDefault();
					move(dragging, i);
					dragging = null;
				}
			}}
		>
			{#if optional}
				<Button
					variant="ghost"
					size="icon-xs"
					{disabled}
					draggable={!disabled}
					aria-label={t('Common.LabelSequence.Tip')}
					ondragstart={(e: DragEvent) => {
						dragging = i;
						e.dataTransfer?.setData('text/plain', String(i));
					}}
					ondragend={() => (dragging = null)}
				>
					<GripVertical />
				</Button>
			{/if}
			<div class="min-w-24 flex-1">
				{#if gui.is_stage_manually}
					<Input
						{disabled}
						aria-label={t('TaskQueue.Fight.StageSelect') + ' ' + (i + 1)}
						{value}
						placeholder={t('Web.Task.Field.CustomStagePlaceholder')}
						oninput={(e: Event) => choose(i, (e.currentTarget as HTMLInputElement).value)}
						onblur={(e: Event) => choose(i, (e.currentTarget as HTMLInputElement).value.trim())}
					/>
				{:else}
					<Select.Root
						type="single"
						value={'s:' + value}
						items={[{ value: 's:', label: current }, ...options]}
						onValueChange={(v: string) => {
							if (v.startsWith('s:')) choose(i, v.slice(2));
						}}
					>
						<Select.Trigger
							{disabled}
							class="w-full min-w-0"
							aria-label={t('TaskQueue.Fight.StageSelect') + ' ' + (i + 1)}
						>
							<span class="truncate">{description}</span>
						</Select.Trigger>
						<Select.Content>
							<Select.Group><Select.Item value="s:" label={current} /></Select.Group>
							{#each Object.entries(groups) as [group, key] (group)}
								{@const choices = options.filter((o) => o.group === group)}
								{#if choices.length}<Select.Group>
										<Select.GroupHeading>{t(key)}</Select.GroupHeading>
										{#each choices as option (option.value)}<Select.Item
												value={option.value}
												label={option.label}
											/>{/each}
									</Select.Group>{/if}
							{/each}
						</Select.Content>
					</Select.Root>
				{/if}
			</div>
			{#if optional && plan.length > 1}
				<Button
					variant="ghost"
					size="icon-xs"
					disabled={disabled || i === 0}
					aria-label={t('TaskQueue.MoveUp')}
					onclick={() => move(i, i - 1)}
				>
					<ChevronUp />
				</Button>
				<Button
					variant="ghost"
					size="icon-xs"
					disabled={disabled || i === plan.length - 1}
					aria-label={t('TaskQueue.MoveDown')}
					onclick={() => move(i, i + 1)}
				>
					<ChevronDown />
				</Button>
				<Button
					variant="ghost"
					size="icon-xs"
					{disabled}
					aria-label={t('Common.Delete')}
					onclick={() =>
						setPlan(
							entry,
							plan.filter((_, index) => i !== index)
						)}
				>
					<X />
				</Button>
			{/if}
		</Field.Field>
	{/each}
	{#if catalog}
		<Field.FieldDescription>
			{#if weeklySkip}{t('Web.Fight.OffDay')}{:else if chosen < 0}{t('Web.Fight.NoStage')}{:else}{t(
					'Web.Fight.Preview',
					{ stage: label(resolve(plan[chosen]) ?? '') }
				)}{/if}
			{#if permanent}
				{t('Web.Fight.Blocked')}{/if}
		</Field.FieldDescription>
	{/if}
	<div class="flex flex-wrap items-center gap-2">
		<Field.FieldTitle>{t('Web.Fight.Today')}</Field.FieldTitle>
		<Button
			variant="ghost"
			size="icon-xs"
			aria-label={t('Web.Operators.Refresh')}
			disabled={stages.loading}
			onclick={() => stages.load()}
		>
			<Refresh />
		</Button>
	</div>
	<div class="flex flex-wrap gap-1">
		{#each tips as row (row.value)}<Badge variant="secondary">{label(row.value)}</Badge>{/each}
	</div>
	{#each events as event, i (i)}
		<Field.FieldDescription title={new Date(event.expire_at).toLocaleString()}>
			{event.stage_name || event.tip} · {remaining(event.expire_at)}
		</Field.FieldDescription>
	{/each}
	{#if stages.failed || (catalog && !catalog.activity_data.available)}
		<Field.FieldDescription>{t('Web.Fight.NoActivity')}</Field.FieldDescription>
	{:else if catalog?.activity_data.stale}<Field.FieldDescription>
			{t('Web.Fight.Stale')}
		</Field.FieldDescription>{/if}
</Field.FieldSet>
