<script lang="ts">
	import { onMount } from 'svelte';
	import * as Field from '$lib/components/ui/field';
	import * as Select from '$lib/components/ui/select';
	import * as AlertDialog from '$lib/components/ui/alert-dialog';
	import { Checkbox } from '$lib/components/ui/checkbox';
	import { tasksSession } from '$lib/api/tasks.svelte.js';
	import { items } from '$lib/api/items.svelte.js';
	import { stages } from '$lib/api/stages.svelte.js';
	import type { TaskEntry, FightGui } from '$lib/api/types.js';
	import { t, getLocale, type MessageKey } from '$lib/i18n/index.svelte.js';
	import { week, unlimited, annihilations, updateFight } from '$lib/tasks/fight-params.js';
	import FightCount from './fight-count.svelte';
	import FightHelp from './fight-help.svelte';
	import FightDrops from './fight-drops.svelte';
	import ParamStageField from './param-stage-field.svelte';

	let {
		entry,
		running,
		advanced = false,
		onError
	}: {
		entry: TaskEntry;
		running: boolean;
		advanced?: boolean;
		onError: (field: string, error: MessageKey | null) => void;
	} = $props();
	const gui = $derived(entry.gui?.fight ?? {});
	const params = $derived(entry.params);
	const activeOnce = $derived(
		running &&
			tasksSession.activeTasks.some(
				(task) => task.index === tasksSession.selectedIndex && task.stone_once
			)
	);
	const once = $derived(activeOnce || tasksSession.stoneOnce.has(entry));
	const savedStone = $derived(Number(params.stone) > 0);
	const useStone = $derived(once || savedStone);
	const allowed = $derived(!!gui.allow_use_stone_save);
	const medicine = $derived(Number(params.medicine ?? 0));
	const times = $derived(Number(params.times ?? unlimited));
	const series = $derived(Number(params.series ?? 1));
	const expire = $derived(
		Number(params.medicine_expire_days ?? (params.expiring_medicine ? 2 : 0))
	);
	const days = $derived(gui.weekly_schedule ?? week);
	const catalog = $derived(stages.catalog);
	const activity = $derived(catalog?.activities.find((a) => a.status === 'open'));
	const activityDays = $derived(
		catalog && activity && activity.expire_at - catalog.now < 48 * 3600000
			? 8 - catalog.day_of_week
			: 0
	);
	const options = $derived(
		[0, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, -1].map((n) => ({
			value: String(n),
			label: n === 0 ? t('Web.Fight.Auto') : n === -1 ? t('TaskQueue.NotSwitch') : String(n)
		}))
	);
	let confirm = $state(false);

	onMount(() => {
		const refresh = () => {
			void stages.load();
			if (!advanced) {
				void items.loadCatalog();
				void items.loadDepot();
			}
		};
		refresh();
		window.addEventListener('focus', refresh);
		const timer = window.setInterval(() => {
			if (!document.hidden) void stages.load();
		}, 60000);
		return () => {
			window.removeEventListener('focus', refresh);
			window.clearInterval(timer);
		};
	});

	function pref(next: Partial<FightGui>) {
		updateFight(entry, next);
	}
	function setStone(on: boolean) {
		if (!on) {
			tasksSession.stoneOnce.delete(entry);
			if (savedStone)
				updateFight(
					entry,
					{ disabled_stone: Number(params.stone), before_stone_medicine: undefined },
					{ stone: 0, medicine: gui.before_stone_medicine ?? params.medicine }
				);
			return;
		}
		const count = Math.min(999, Math.max(1, gui.disabled_stone ?? 1));
		if (!allowed) {
			pref({ disabled_stone: count });
			tasksSession.stoneOnce.add(entry);
		} else {
			updateFight(
				entry,
				{ allow_use_stone_save: true, before_stone_medicine: medicine, disabled_stone: undefined },
				{ stone: count, medicine: 999 }
			);
		}
	}
	function toggleDay(day: number, on: boolean) {
		pref({ weekly_schedule: week.filter((d) => (d === day ? on : days.includes(d))) });
	}
	function weekday(day: number) {
		return new Intl.DateTimeFormat(getLocale(), { weekday: 'short', timeZone: 'UTC' }).format(
			new Date(Date.UTC(2024, 0, day))
		);
	}
</script>

{#snippet check(
	key: MessageKey,
	checked: boolean,
	change: (checked: boolean) => void,
	disabled = false,
	tip?: MessageKey
)}
	<div class="flex min-w-0 items-center gap-2">
		<Checkbox id={'fight-' + key} {checked} onCheckedChange={change} {disabled} />
		<Field.FieldLabel for={'fight-' + key}>{t(key)}</Field.FieldLabel>
		{#if tip}<FightHelp text={t(tip)} />{/if}
	</div>
{/snippet}

{#snippet select(
	key: MessageKey,
	value: string,
	choices: { value: string; label: string }[],
	change: (v: string) => void,
	disabled = false
)}
	<Select.Root
		type="single"
		{value}
		items={choices}
		onValueChange={(v: string) => {
			if (v) change(v);
		}}
	>
		<Select.Trigger aria-label={t(key)} {disabled} class="min-w-28 flex-1">
			<Select.Value />
		</Select.Trigger>
		<Select.Content>
			<Select.Group>
				{#each choices as item (item.value)}<Select.Item {...item} />{/each}
			</Select.Group>
		</Select.Content>
	</Select.Root>
{/snippet}

<Field.FieldGroup class="gap-4">
	{#if !advanced}
		<Field.FieldGroup class="grid grid-cols-[repeat(auto-fit,minmax(min(100%,14rem),1fr))] gap-3">
			<Field.Field orientation="horizontal" class="flex-wrap justify-between">
				{@render check(
					'TaskQueue.Fight.UseSanityPotion',
					useStone || medicine > 0,
					(on) =>
						updateFight(
							entry,
							{ disabled_medicine: on ? undefined : medicine },
							{ medicine: on ? Math.max(1, gui.disabled_medicine ?? 1) : 0 }
						),
					useStone
				)}
				<FightCount
					name="medicine"
					label={t('TaskQueue.Fight.UseSanityPotion')}
					value={once ? 999 : medicine > 0 ? medicine : (gui.disabled_medicine ?? 1)}
					disabled={useStone}
					{onError}
					onchange={(n: number) =>
						medicine > 0
							? updateFight(entry, { disabled_medicine: n === 0 ? 0 : undefined }, { medicine: n })
							: pref({ disabled_medicine: n })}
				/>
			</Field.Field>
			<Field.Field orientation="horizontal" class="flex-wrap justify-between">
				{@render check(
					'TaskQueue.Fight.UseOriginitePrime',
					useStone,
					setStone,
					running,
					'Web.Fight.StoneTip'
				)}
				<FightCount
					name="stone"
					label={t('TaskQueue.Fight.UseOriginitePrime')}
					min={1}
					value={savedStone ? Number(params.stone) : (gui.disabled_stone ?? 1)}
					disabled={running && !savedStone}
					{onError}
					onchange={(n: number) =>
						savedStone ? updateFight(entry, {}, { stone: n }) : pref({ disabled_stone: n })}
				/>
			</Field.Field>
			<Field.Field orientation="horizontal" class="flex-wrap justify-between">
				{@render check('TaskQueue.Fight.PerformBattles', times !== unlimited, (on) =>
					updateFight(
						entry,
						{ disabled_times: on ? undefined : times },
						{ times: on ? (gui.disabled_times ?? 1) : unlimited }
					)
				)}
				<FightCount
					name="times"
					label={t('TaskQueue.Fight.PerformBattles')}
					value={times === unlimited ? (gui.disabled_times ?? 1) : times}
					{onError}
					onchange={(n: number) =>
						times === unlimited
							? pref({ disabled_times: n })
							: updateFight(entry, {}, { times: n })}
				/>
			</Field.Field>
		</Field.FieldGroup>
		{#if useStone}<Field.FieldDescription>
				{t(
					once
						? activeOnce
							? 'Web.Fight.OnceActive'
							: 'Web.Fight.Once'
						: allowed
							? 'Web.Fight.Saved'
							: 'Web.Fight.StoneConfirm'
				)}
			</Field.FieldDescription>{/if}
		<FightDrops {entry} {running} {onError} />
		{#if !gui.hide_series}
			<Field.Field orientation="horizontal">
				<Field.FieldLabel>{t('TaskQueue.Fight.Series')}</Field.FieldLabel>
				<FightHelp text={t('TaskQueue.Fight.Series.Tip')} />
				{@render select('TaskQueue.Fight.Series', String(series), options, (v) =>
					updateFight(entry, {}, { series: Number(v) })
				)}
			</Field.Field>
		{/if}
		{#if series > 0 && times !== unlimited && times % series !== 0}
			<Field.FieldDescription>{t('Web.Fight.Remainder')}</Field.FieldDescription>
		{/if}
		<ParamStageField {entry} disabled={running} />
	{:else}
		<Field.Field orientation="horizontal" class="flex-wrap">
			{@render check(
				'TaskQueue.Annihilation.UseCustom',
				!!gui.use_custom_annihilation,
				(on) => pref({ use_custom_annihilation: on }),
				running
			)}
			{#if gui.use_custom_annihilation}
				{@render select(
					'TaskQueue.Annihilation.UseCustom',
					gui.annihilation_stage ?? 'Annihilation',
					annihilations(),
					(v) => pref({ annihilation_stage: v }),
					running
				)}
			{/if}
		</Field.Field>
		{@render check(
			'TaskQueue.Fight.DrGrandet',
			!!params.DrGrandet,
			(on) => updateFight(entry, {}, { DrGrandet: on }),
			false,
			'TaskQueue.Fight.DrGrandet.Tip'
		)}
		<Field.Field orientation="horizontal" class="flex-wrap">
			{@render check(
				'TaskQueue.Fight.InfiniteExpiringMedicine',
				expire > 0,
				(on) =>
					updateFight(
						entry,
						{ disabled_medicine_expire_days: on ? undefined : expire },
						{
							medicine_expire_days: on ? gui.disabled_medicine_expire_days || 2 : 0,
							expiring_medicine: undefined
						}
					),
				false,
				'TaskQueue.Fight.MedicineExpireDays.Tip'
			)}
			{#if expire > 0}
				<FightCount
					name="medicine_expire_days"
					label={t('TaskQueue.Fight.InfiniteExpiringMedicine')}
					value={expire}
					min={1}
					max={30}
					{onError}
					onchange={(n: number) =>
						updateFight(entry, {}, { medicine_expire_days: n, expiring_medicine: undefined })}
				/>
			{/if}
		</Field.Field>
		<Field.Field>
			{@render check(
				'TaskQueue.Fight.UseExpireMedicineForActivity',
				!!gui.use_expire_medicine_for_activity,
				(on) => pref({ use_expire_medicine_for_activity: on }),
				running
			)}
			{#if gui.use_expire_medicine_for_activity}
				<Field.FieldDescription>
					{#if activity && catalog}{activity.stage_name} · {t('Web.Fight.Remaining', {
							hours: Math.ceil((activity.expire_at - catalog.now) / 3600000)
						})}
					{:else}{t('Web.Fight.NoWindow')}{/if}
					· {t('Web.Fight.Effective', { days: Math.max(expire, activityDays) })}
				</Field.FieldDescription>
			{/if}
		</Field.Field>
		{@render check('TaskQueue.Fight.HideSeries', !!gui.hide_series, (on) =>
			pref({ hide_series: on })
		)}
		{@render check(
			'TaskQueue.Fight.AllowUseStoneSave',
			allowed,
			(on) => {
				if (on) confirm = true;
				else {
					setStone(false);
					pref({ allow_use_stone_save: false });
				}
			},
			running,
			'Web.Fight.StoneTip'
		)}
		<Field.FieldSeparator />
		{@render check(
			'TaskQueue.CustomStageCode',
			!!gui.is_stage_manually,
			(on) => pref({ is_stage_manually: on }),
			running,
			'Web.Fight.ManualTip'
		)}
		<Field.Field orientation="horizontal" class="flex-wrap">
			<Field.FieldLabel>{t('TaskQueue.Fight.StageResetMode')}</Field.FieldLabel>
			{@render select(
				'TaskQueue.Fight.StageResetMode',
				gui.stage_reset_mode ?? 'ignore',
				[
					{ value: 'ignore', label: t('TaskQueue.NotSwitch') },
					{ value: 'current', label: t('TaskQueue.Stage.Label.Default') }
				],
				(v) => pref({ stage_reset_mode: v === 'current' ? 'current' : 'ignore' }),
				running || !!gui.is_stage_manually
			)}
		</Field.Field>
		{@render check(
			'TaskQueue.Fight.UseAlternateStage',
			!!gui.use_optional_stage,
			(on) =>
				pref(
					on
						? {
								use_optional_stage: true,
								hide_unavailable_stage: false,
								stage_reset_mode: 'ignore'
							}
						: { use_optional_stage: false }
				),
			running
		)}
		{@render check(
			'TaskQueue.Fight.HideUnavailableStage',
			!!gui.hide_unavailable_stage,
			(on) =>
				pref(
					on
						? { hide_unavailable_stage: true, use_optional_stage: false }
						: { hide_unavailable_stage: false }
				),
			running || !!gui.use_weekly_schedule
		)}
		<Field.FieldSet class="gap-2">
			{@render check(
				'TaskQueue.UseWeeklySchedule',
				!!gui.use_weekly_schedule,
				(on) =>
					pref(
						on
							? { use_weekly_schedule: true, hide_unavailable_stage: false }
							: { use_weekly_schedule: false }
					),
				running,
				'Web.Fight.WeeklyTip'
			)}
			{#if gui.use_weekly_schedule}
				<div class="flex flex-wrap gap-3">
					{#each week as d (d)}
						<Field.FieldLabel>
							<Checkbox
								disabled={running}
								checked={days.includes(d)}
								onCheckedChange={(on: boolean) => toggleDay(d, on)}
							/>{weekday(d)}
						</Field.FieldLabel>
					{/each}
				</div>
			{/if}
		</Field.FieldSet>
		<Field.FieldSeparator />
	{/if}
</Field.FieldGroup>
<AlertDialog.Root bind:open={confirm}>
	<AlertDialog.Content>
		<AlertDialog.Header>
			<AlertDialog.Title>{t('TaskQueue.Fight.AllowUseStoneSave')}</AlertDialog.Title>
			<AlertDialog.Description>{t('Web.Fight.StoneWarning')}</AlertDialog.Description>
		</AlertDialog.Header><AlertDialog.Footer>
			<AlertDialog.Cancel>{t('Common.Cancel')}</AlertDialog.Cancel>
			<AlertDialog.Action
				variant="destructive"
				onclick={() => {
					confirm = false;
					tasksSession.stoneOnce.delete(entry);
					pref({ allow_use_stone_save: true });
				}}
			>
				{t('Common.Ok')}
			</AlertDialog.Action>
		</AlertDialog.Footer>
	</AlertDialog.Content>
</AlertDialog.Root>
