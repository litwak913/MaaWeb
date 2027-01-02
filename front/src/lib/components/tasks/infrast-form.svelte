<script lang="ts">
	import { Checkbox } from '$lib/components/ui/checkbox/index.js';
	import * as Field from '$lib/components/ui/field/index.js';
	import * as Select from '$lib/components/ui/select/index.js';
	import { Slider } from '$lib/components/ui/slider/index.js';
	import { tasksSession } from '$lib/api/tasks.svelte.js';
	import type { TaskEntry } from '$lib/api/types.js';
	import { getLocale, t, type MessageKey } from '$lib/i18n/index.svelte.js';
	import {
		MODE_CUSTOM,
		MODE_NORMAL,
		MODE_ROTATION,
		WEEK,
		infrastBool,
		infrastDrones,
		modeOf,
		percentToThreshold,
		thresholdPercent,
		updateInfrast,
		type InfrastBoolField
	} from '$lib/tasks/infrast-params.js';
	import { enumValueKey, enumValueLabel } from '$lib/tasks/param-schema.js';
	import InfrastFacilityField from './infrast-facility-field.svelte';
	import InfrastFiammettaField from './infrast-fiammetta-field.svelte';
	import InfrastPlanField from './infrast-plan-field.svelte';
	import ParamHelp from './param-help.svelte';

	/** 模式展示顺序对齐 WPF InfrastModeList：常规 / 轮换 / 自定义。 */
	const MODE_VALUES: readonly unknown[] = [MODE_NORMAL, MODE_ROTATION, MODE_CUSTOM];
	const DRONE_FALLBACK: readonly unknown[] = [
		'_NotUse',
		'Money',
		'SyntheticJade',
		'CombatRecord',
		'PureGold',
		'OriginStone',
		'Chip'
	];

	let {
		entry,
		running,
		advanced = false,
		issues
	}: {
		entry: TaskEntry;
		running: boolean;
		advanced?: boolean;
		issues: Map<string, MessageKey>;
	} = $props();

	const descriptor = $derived(tasksSession.descriptorFor(entry.type));
	const mode = $derived(modeOf(entry));
	/** 模式、设施、方案和周排班在启动时确定。 */
	const nextRunLocked = $derived(running);

	function withCurrent(values: readonly unknown[], current: unknown): unknown[] {
		if (current === undefined) return [...values];
		return values.some((value) => enumValueKey(value) === enumValueKey(current))
			? [...values]
			: [...values, current];
	}

	function enumItems(field: string, values: readonly unknown[]) {
		return values.map((value) => ({
			value: enumValueKey(value),
			label: enumValueLabel('Infrast', field, value, t)
		}));
	}

	const modeValues = $derived(withCurrent(MODE_VALUES, entry.params.mode));
	const modeItems = $derived(enumItems('mode', modeValues));
	const modeValue = $derived(enumValueKey(entry.params.mode ?? MODE_NORMAL));

	const droneBase = $derived(
		descriptor?.fields.find((field) => field.name === 'drones')?.values ?? DRONE_FALLBACK
	);
	const droneValues = $derived(withCurrent(droneBase, entry.params.drones));
	const droneItems = $derived(enumItems('drones', droneValues));
	const droneValue = $derived(enumValueKey(infrastDrones(entry)));
	const dronesDisabled = $derived(mode === MODE_CUSTOM);

	const percent = $derived(thresholdPercent(entry.params.threshold));

	const weekly = $derived(entry.gui?.infrast?.use_weekly_schedule === true);
	const days = $derived(entry.gui?.infrast?.weekly_schedule ?? WEEK);

	function bool(name: InfrastBoolField): boolean {
		return infrastBool(entry, name);
	}

	function setBool(name: InfrastBoolField, on: boolean): void {
		updateInfrast(entry, {}, { [name]: on });
	}

	function setMode(next: string): void {
		const value = modeValues.find((item) => enumValueKey(item) === next);
		if (value === undefined || nextRunLocked) return;
		updateInfrast(entry, {}, { mode: value });
	}

	function setDrones(next: string): void {
		const value = droneValues.find((item) => enumValueKey(item) === next);
		if (value === undefined || dronesDisabled) return;
		updateInfrast(entry, {}, { drones: value });
	}

	function toggleWeekly(on: boolean): void {
		updateInfrast(entry, { use_weekly_schedule: on || undefined });
	}

	function toggleDay(day: number, on: boolean): void {
		updateInfrast(entry, {
			weekly_schedule: WEEK.filter((item) => (item === day ? on : days.includes(item)))
		});
	}

	function weekday(day: number): string {
		return new Intl.DateTimeFormat(getLocale(), { weekday: 'short', timeZone: 'UTC' }).format(
			new Date(Date.UTC(2024, 0, day))
		);
	}
</script>

{#snippet check(
	key: MessageKey,
	checked: boolean,
	change: (checked: boolean) => void,
	tip?: MessageKey,
	disabled = false
)}
	<div class="flex min-w-0 items-center gap-2">
		<Checkbox id={`infrast-${key}`} {checked} {disabled} onCheckedChange={change} />
		<Field.FieldLabel for={`infrast-${key}`}>{t(key)}</Field.FieldLabel>
		{#if tip}<ParamHelp text={t(tip)} />{/if}
	</div>
{/snippet}

<Field.FieldGroup class="gap-4">
	{#if !advanced}
		<Field.Field data-invalid={issues.has('mode')} data-disabled={nextRunLocked}>
			<div class="flex items-center gap-1.5">
				<Field.FieldLabel for="infrast-mode">{t('Infrast.Mode')}</Field.FieldLabel>
				{#if mode === MODE_ROTATION}
					<ParamHelp text={t('Infrast.Mode.Rotation.Tip')} />
				{/if}
			</div>
			<Select.Root type="single" value={modeValue} items={modeItems} onValueChange={setMode}>
				<Select.Trigger id="infrast-mode" class="w-full" disabled={nextRunLocked}>
					<Select.Value placeholder={t('Web.Task.Field.SelectPlaceholder')} />
				</Select.Trigger>
				<Select.Content>
					<Select.Group>
						{#each modeItems as item (item.value)}
							<Select.Item value={item.value} label={item.label} />
						{/each}
					</Select.Group>
				</Select.Content>
			</Select.Root>
			{#if issues.has('mode')}
				<Field.FieldError>{t(issues.get('mode')!)}</Field.FieldError>
			{:else if nextRunLocked}
				<Field.FieldDescription>{t('Web.Task.Field.TakesEffectNextRun')}</Field.FieldDescription>
			{/if}
		</Field.Field>

		{#if mode === MODE_CUSTOM}
			<InfrastPlanField
				{entry}
				disabled={nextRunLocked}
				invalid={issues.has('filename') || issues.has('plan_index')}
				inputId="infrast-plan"
				errorKey={issues.get('filename') ?? null}
				planErrorKey={issues.get('plan_index') ?? null}
			/>
			{#if nextRunLocked}
				<Field.FieldDescription>{t('Web.Task.Field.TakesEffectNextRun')}</Field.FieldDescription>
			{/if}
		{/if}

		<Field.Field data-invalid={issues.has('drones')} data-disabled={dronesDisabled}>
			<Field.FieldLabel for="infrast-drones">{t('Infrast.DroneUsage')}</Field.FieldLabel>
			<Select.Root type="single" value={droneValue} items={droneItems} onValueChange={setDrones}>
				<Select.Trigger
					id="infrast-drones"
					class="w-full"
					disabled={dronesDisabled}
					aria-invalid={issues.has('drones')}
				>
					<Select.Value placeholder={t('Web.Task.Field.SelectPlaceholder')} />
				</Select.Trigger>
				<Select.Content>
					<Select.Group>
						{#each droneItems as item (item.value)}
							<Select.Item value={item.value} label={item.label} />
						{/each}
					</Select.Group>
				</Select.Content>
			</Select.Root>
			{#if issues.has('drones')}
				<Field.FieldError>{t(issues.get('drones')!)}</Field.FieldError>
			{:else if dronesDisabled}
				<Field.FieldDescription>{t('Web.Infrast.DronesCustomDisabled')}</Field.FieldDescription>
			{/if}
		</Field.Field>

		{#if mode === MODE_ROTATION}
			<Field.FieldDescription>{t('Infrast.Mode.Rotation.Requirement')}</Field.FieldDescription>
		{:else}
			<Field.Field data-invalid={issues.has('threshold')}>
				<div class="flex items-center gap-1.5">
					<Field.FieldLabel for="infrast-threshold">{t('Infrast.DormThreshold')}</Field.FieldLabel>
					<ParamHelp text={t('Infrast.DormThreshold.Tip')} />
					<span class="text-sm text-muted-foreground tabular-nums">{percent}%</span>
				</div>
				<Slider
					type="single"
					value={percent}
					min={0}
					max={100}
					step={1}
					onValueChange={(next: number) =>
						updateInfrast(entry, {}, { threshold: percentToThreshold(next) })}
				/>
				{#if issues.has('threshold')}
					<Field.FieldError>{t(issues.get('threshold')!)}</Field.FieldError>
				{/if}
			</Field.Field>
		{/if}

		<InfrastFacilityField
			{entry}
			disabled={nextRunLocked}
			invalid={issues.has('facility')}
			inputId="infrast-facility"
			errorKey={issues.get('facility') ?? null}
		/>
	{:else}
		{#if mode !== MODE_ROTATION}
			{@render check('Infrast.Dorm.TrustEnabled', bool('dorm_trust_enabled'), (on) =>
				setBool('dorm_trust_enabled', on)
			)}
			{@render check(
				'Infrast.Dorm.FilterNotStationed',
				bool('dorm_notstationed_enabled'),
				(on) => setBool('dorm_notstationed_enabled', on),
				'Infrast.Dorm.FilterNotStationed.Tip'
			)}
		{/if}
		{@render check('Infrast.OriginiumShardAutoReplenishment', bool('replenish'), (on) =>
			setBool('replenish', on)
		)}
		{@render check('Infrast.Reception.MessageBoardReceive', bool('reception_message_board'), (on) =>
			setBool('reception_message_board', on)
		)}
		{@render check(
			'Infrast.Reception.ClueExchange',
			bool('reception_clue_exchange'),
			(on) => setBool('reception_clue_exchange', on),
			'Infrast.Reception.ClueExchange.Tip'
		)}
		{@render check('Infrast.Reception.SendClue', bool('reception_send_clue'), (on) =>
			setBool('reception_send_clue', on)
		)}
		{@render check('Infrast.ContinueTraining', bool('continue_training'), (on) =>
			setBool('continue_training', on)
		)}

		{#if mode === MODE_NORMAL}
			{@render check(
				'Infrast.Fiammetta.Recovery',
				bool('fiammetta_recovery_enabled'),
				(on) => setBool('fiammetta_recovery_enabled', on),
				'Infrast.Fiammetta.Recovery.Tip'
			)}
			{#if bool('fiammetta_recovery_enabled')}
				<InfrastFiammettaField {entry} disabled={false} />
			{/if}
			{@render check(
				'Infrast.UsePinusSylvestris',
				bool('use_pinus_sylvestris'),
				(on) => setBool('use_pinus_sylvestris', on),
				'Infrast.UsePinusSylvestris.Tip'
			)}
			{@render check(
				'Infrast.UsePerceptionInformation',
				bool('use_perception_information'),
				(on) => setBool('use_perception_information', on),
				'Infrast.UsePerceptionInformation.Tip'
			)}
			{@render check(
				'Infrast.UseWorldlyPlight',
				bool('use_worldly_plight'),
				(on) => setBool('use_worldly_plight', on),
				'Infrast.UseWorldlyPlight.Tip'
			)}
			{@render check(
				'Infrast.UseAbyssalHunter',
				bool('use_abyssal_hunter'),
				(on) => setBool('use_abyssal_hunter', on),
				'Infrast.UseAbyssalHunter.Tip'
			)}
		{:else}
			<Field.FieldDescription>{t('Web.Infrast.NormalOnlyHint')}</Field.FieldDescription>
		{/if}

		<Field.FieldSeparator />
		<Field.FieldSet class="gap-2" data-disabled={nextRunLocked}>
			<Field.FieldLegend variant="label">
				{@render check(
					'TaskQueue.UseWeeklySchedule',
					weekly,
					toggleWeekly,
					'TaskQueue.UseWeeklySchedule.Tip',
					nextRunLocked
				)}
			</Field.FieldLegend>
			{#if weekly}
				<div class="flex flex-wrap gap-3">
					{#each WEEK as day (day)}
						<Field.FieldLabel>
							<Checkbox
								disabled={nextRunLocked}
								checked={days.includes(day)}
								onCheckedChange={(on: boolean) => toggleDay(day, on)}
							/>{weekday(day)}
						</Field.FieldLabel>
					{/each}
				</div>
			{/if}
		</Field.FieldSet>
	{/if}
</Field.FieldGroup>
