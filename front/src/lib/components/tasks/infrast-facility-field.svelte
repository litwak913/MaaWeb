<script lang="ts">
	import { Badge } from '$lib/components/ui/badge/index.js';
	import { Button } from '$lib/components/ui/button/index.js';
	import { Checkbox } from '$lib/components/ui/checkbox/index.js';
	import * as Field from '$lib/components/ui/field/index.js';
	import { Label } from '$lib/components/ui/label/index.js';
	import ChevronDownIcon from '@lucide/svelte/icons/chevron-down';
	import ChevronUpIcon from '@lucide/svelte/icons/chevron-up';
	import type { TaskEntry } from '$lib/api/types.js';
	import { t, type MessageKey } from '$lib/i18n/index.svelte.js';
	import {
		MODE_NORMAL,
		MODE_ROTATION,
		ROTATION_SKIPPED,
		displayRooms,
		enabledOrder,
		modeOf,
		moveRoom,
		setAllRooms,
		toggleRoom
	} from '$lib/tasks/infrast-params.js';
	import { facilityLabelKey } from '$lib/tasks/param-schema.js';
	import ParamHelp from './param-help.svelte';

	let {
		entry,
		disabled,
		invalid,
		inputId,
		errorKey
	}: {
		entry: TaskEntry;
		disabled: boolean;
		invalid: boolean;
		inputId: string;
		errorKey: MessageKey | null;
	} = $props();

	const mode = $derived(modeOf(entry));
	/** 常规模式 core 只看启用集合，顺序不参与调度，因此不提供排序控件。 */
	const ordered = $derived(mode !== MODE_NORMAL);
	const rooms = $derived(displayRooms(entry));
	const order = $derived(new Map(enabledOrder(entry).map((room, index) => [room, index + 1])));

	function labelFor(room: string): string {
		const key = facilityLabelKey(room);
		return key ? t(key) : room;
	}
</script>

<Field.Field data-invalid={invalid || errorKey !== null} data-disabled={disabled}>
	<div class="flex items-center gap-1.5">
		<Field.FieldLabel>{t('Infrast.FacilitySelection')}</Field.FieldLabel>
		<ParamHelp text={t('Infrast.FacilitySelection.Tip')} />
	</div>

	<div class="flex flex-col gap-1">
		{#each rooms as item, index (item.room)}
			{@const checkboxId = `${inputId}-${item.room}`}
			{@const position = order.get(item.room) ?? 0}
			<div class="flex items-center gap-2">
				<Checkbox
					id={checkboxId}
					checked={item.enabled}
					{disabled}
					aria-invalid={invalid}
					onCheckedChange={(checked) => toggleRoom(entry, item.room, checked === true)}
				/>
				<Label for={checkboxId} class="min-w-0 flex-1 font-normal">{labelFor(item.room)}</Label>
				{#if mode === MODE_ROTATION && ROTATION_SKIPPED.has(item.room)}
					<span class="text-xs text-muted-foreground">{t('Web.Infrast.RotationSkipped')}</span>
				{/if}
				{#if ordered && position > 0}
					<Badge variant="secondary" class="tabular-nums">{position}</Badge>
				{/if}
				{#if ordered}
					<Button
						variant="ghost"
						size="icon-xs"
						disabled={disabled || index === 0}
						aria-label={t('TaskQueue.MoveUp')}
						title={t('TaskQueue.MoveUp')}
						onclick={() => moveRoom(entry, item.room, -1)}
					>
						<ChevronUpIcon />
					</Button>
					<Button
						variant="ghost"
						size="icon-xs"
						disabled={disabled || index === rooms.length - 1}
						aria-label={t('TaskQueue.MoveDown')}
						title={t('TaskQueue.MoveDown')}
						onclick={() => moveRoom(entry, item.room, 1)}
					>
						<ChevronDownIcon />
					</Button>
				{/if}
			</div>
		{/each}
	</div>

	<div class="flex gap-2">
		<Button variant="outline" size="sm" {disabled} onclick={() => setAllRooms(entry, true)}>
			{t('TaskQueue.SelectAll')}
		</Button>
		<Button variant="outline" size="sm" {disabled} onclick={() => setAllRooms(entry, false)}>
			{t('Common.Clear')}
		</Button>
	</div>

	{#if ordered}
		<Field.FieldDescription>{t('Web.Infrast.FacilityOrderHint')}</Field.FieldDescription>
	{/if}
	{#if errorKey}
		<Field.FieldError>{t(errorKey)}</Field.FieldError>
	{/if}
</Field.Field>
