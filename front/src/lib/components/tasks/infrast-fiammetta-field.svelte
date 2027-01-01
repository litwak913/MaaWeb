<script lang="ts">
	import * as Field from '$lib/components/ui/field/index.js';
	import * as Select from '$lib/components/ui/select/index.js';
	import type { TaskEntry } from '$lib/api/types.js';
	import { t } from '$lib/i18n/index.svelte.js';
	import {
		FIAMMETTA_TARGETS,
		fiammettaSlots,
		setFiammettaTarget
	} from '$lib/tasks/infrast-params.js';
	import ParamHelp from './param-help.svelte';

	/** 后两个槽位可选的「无」哨兵值（WPF Infrast.Fiammetta.Target.None）。 */
	const NONE_VALUE = '__none__';
	const SLOTS: readonly (0 | 1 | 2)[] = [0, 1, 2];

	let { entry, disabled }: { entry: TaskEntry; disabled: boolean } = $props();

	const slots = $derived(fiammettaSlots(entry));

	function optionsFor(slot: 0 | 1 | 2): { value: string; label: string }[] {
		const current = slots[slot];
		const others = new Set(slots.filter((_, index) => index !== slot && slots[index]));
		const options: { value: string; label: string }[] = [];
		if (slot > 0) {
			options.push({ value: NONE_VALUE, label: t('Infrast.Fiammetta.Target.None') });
		}
		for (const option of FIAMMETTA_TARGETS) {
			if (option.value !== current && others.has(option.value)) continue;
			options.push({ value: option.value, label: t(option.labelKey) });
		}
		if (current && !FIAMMETTA_TARGETS.some((option) => option.value === current)) {
			options.push({ value: current, label: current });
		}
		return options;
	}

	function valueFor(slot: 0 | 1 | 2): string {
		return slots[slot] || (slot === 0 ? '' : NONE_VALUE);
	}

	function handle(slot: 0 | 1 | 2, next: string): void {
		if (disabled) return;
		setFiammettaTarget(entry, slot, next === NONE_VALUE ? '' : next);
	}
</script>

<Field.Field data-disabled={disabled}>
	<div class="flex items-center gap-1.5">
		<Field.FieldLabel>{t('Infrast.Fiammetta.Targets')}</Field.FieldLabel>
		<ParamHelp text={t('Infrast.Fiammetta.Targets.Tip')} />
	</div>

	<div class="grid gap-2 sm:grid-cols-3">
		{#each SLOTS as slot (slot)}
			{@const options = optionsFor(slot)}
			<Select.Root
				type="single"
				value={valueFor(slot)}
				items={options}
				onValueChange={(next: string) => handle(slot, next)}
			>
				<Select.Trigger
					class="w-full"
					{disabled}
					aria-label={`${t('Infrast.Fiammetta.Targets')} ${slot + 1}`}
				>
					<Select.Value placeholder={t('Web.Task.Field.SelectPlaceholder')} />
				</Select.Trigger>
				<Select.Content>
					<Select.Group>
						{#each options as option (option.value)}
							<Select.Item value={option.value} label={option.label} />
						{/each}
					</Select.Group>
				</Select.Content>
			</Select.Root>
		{/each}
	</div>
</Field.Field>
