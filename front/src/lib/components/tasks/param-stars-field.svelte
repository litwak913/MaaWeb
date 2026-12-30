<script lang="ts">
	import type { TaskEntry } from '$lib/api/types.js';
	import { Checkbox } from '$lib/components/ui/checkbox/index.js';
	import * as Field from '$lib/components/ui/field/index.js';
	import * as Select from '$lib/components/ui/select/index.js';
	import { t, type MessageKey } from '$lib/i18n/index.svelte.js';
	import { levels, toggleLevel } from '$lib/tasks/recruit-params.js';

	let {
		entry,
		disabled,
		errorKey,
		onchange
	}: {
		entry: TaskEntry;
		disabled: boolean;
		errorKey?: MessageKey;
		onchange: (next: TaskEntry) => void;
	} = $props();

	const id = $props.id();
	const stars = [3, 4, 5, 6];
	const hours = options([1, 2, 3, 4, 5, 6, 7, 8, 9]);
	const minutes = options([0, 10, 20, 30, 40, 50]);
	const confirmed = $derived(levels(entry.params.confirm));
	const selected = $derived(levels(entry.params.select));
	const setTime = $derived(entry.params.set_time !== false);
	const times = $derived((entry.params.recruitment_time ?? {}) as Record<string, number>);
	const custom = $derived(
		selected.some((level) => level === 3 || !confirmed.includes(level)) ||
			confirmed.some(
				(level) => !stars.includes(level) || (level !== 3 && !selected.includes(level))
			) ||
			stars.some((level) => {
				const time = times[level] ?? 540;
				return time < 60 || time > 540 || time % 10 !== 0 || (level >= 5 && time !== 540);
			})
	);

	function options(values: number[]) {
		return values.map((n) => ({ value: String(n), label: String(n).padStart(2, '0') }));
	}

	function updateTime(level: number, value: number): void {
		const recruitment_time = { '3': 540, '4': 540, '5': 540, '6': 540, ...times, [level]: value };
		onchange({ ...entry, params: { ...entry.params, recruitment_time } });
	}
</script>

{#snippet picker(
	items: ReturnType<typeof options>,
	value: number,
	label: string,
	locked: boolean,
	update: (n: number) => void
)}
	<Select.Root
		type="single"
		{items}
		value={String(value)}
		onValueChange={(next) => {
			if (next && !locked) update(Number(next));
		}}
	>
		<Select.Trigger size="sm" disabled={locked} aria-label={label} aria-invalid={!!errorKey}>
			<Select.Value />
		</Select.Trigger>
		<Select.Content>
			<Select.Group>
				{#each items as item (item.value)}
					<Select.Item {...item} />
				{/each}
			</Select.Group>
		</Select.Content>
	</Select.Root>
{/snippet}

<Field.FieldSet>
	<Field.FieldLegend variant="label">{t('Web.Task.Field.recruitment_time')}</Field.FieldLegend>
	<Field.FieldGroup class="gap-3">
		{#each stars as level (level)}
			{@const checked = confirmed.includes(level)}
			{@const locked = disabled || (level === 6 && !checked)}
			{@const timeLocked = disabled || !checked || !setTime}
			{@const time = Number.isInteger(times[level])
				? Math.max(60, Math.min(540, times[level]))
				: 540}
			{@const hour = Math.floor(time / 60)}
			{@const minute = Math.floor((time % 60) / 10) * 10}
			<Field.Field
				orientation="horizontal"
				class="flex-wrap justify-between"
				data-invalid={!!errorKey}
			>
				<div class="flex items-center gap-2" data-disabled={locked}>
					<Checkbox
						id="{id}-{level}"
						{checked}
						disabled={locked}
						aria-invalid={!!errorKey}
						onCheckedChange={(value) => onchange(toggleLevel(entry, level, value === true))}
					/>
					<Field.FieldLabel for="{id}-{level}">
						{t('Web.Recruit.AutoConfirm', { level })}
					</Field.FieldLabel>
				</div>
				{#if level <= 4}
					<div class="flex items-center gap-1">
						{@render picker(hours, hour, t('Web.Recruit.Hour', { level }), timeLocked, (h) =>
							updateTime(level, h === 9 ? 540 : h * 60 + minute)
						)}
						<span aria-hidden="true">:</span>
						{@render picker(
							minutes,
							minute,
							t('Web.Recruit.Minute', { level }),
							timeLocked || hour === 9,
							(m) => updateTime(level, hour * 60 + m)
						)}
					</div>
				{:else}
					<span class="text-sm text-muted-foreground">
						{time === 540 ? t('Web.Recruit.FixedTime') : t('Web.Recruit.CustomTime', { time })}
					</span>
				{/if}
			</Field.Field>
		{/each}
	</Field.FieldGroup>
	<Field.FieldDescription>{t('Recruit.AutoSelectLevel6.Tip')}</Field.FieldDescription>
	{#if !setTime}
		<Field.FieldDescription>{t('Web.Recruit.TimeDisabled')}</Field.FieldDescription>
	{/if}
	{#if custom}
		<Field.FieldDescription>{t('Web.Recruit.Custom')}</Field.FieldDescription>
	{/if}
	{#if errorKey}
		<Field.FieldError>{t(errorKey)}</Field.FieldError>
	{/if}
</Field.FieldSet>
