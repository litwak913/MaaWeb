<script lang="ts">
	import { Badge } from "$lib/components/ui/badge/index.js";
	import { Button } from "$lib/components/ui/button/index.js";
	import { Checkbox } from "$lib/components/ui/checkbox/index.js";
	import { Label } from "$lib/components/ui/label/index.js";
	import ChevronDownIcon from "@lucide/svelte/icons/chevron-down";
	import ChevronUpIcon from "@lucide/svelte/icons/chevron-up";
	import XIcon from "@lucide/svelte/icons/x";
	import { t } from "$lib/i18n/index.svelte.js";
	import {
		FACILITY_OPTIONS,
		facilityLabelKey,
	} from "$lib/tasks/param-schema.js";

	let {
		value,
		disabled,
		inputId,
		invalid,
		onchange,
	}: {
		value: unknown;
		disabled: boolean;
		inputId: string;
		invalid: boolean;
		onchange: (value: unknown) => void;
	} = $props();

	const selected = $derived(
		Array.isArray(value)
			? value.filter((item): item is string => typeof item === "string")
			: [],
	);

	function labelFor(facility: string): string {
		const key = facilityLabelKey(facility);
		return key ? t(key) : facility;
	}

	function toggle(facility: string, checked: boolean): void {
		if (disabled) {
			return;
		}
		const next = [...selected].filter((item) => item !== facility);
		if (checked) {
			next.push(facility);
		}
		onchange(next);
	}

	function removeAt(index: number): void {
		if (disabled) {
			return;
		}
		onchange(selected.filter((_, current) => current !== index));
	}

	function moveAt(index: number, delta: -1 | 1): void {
		if (disabled) {
			return;
		}
		const target = index + delta;
		if (target < 0 || target >= selected.length) {
			return;
		}
		const next = [...selected];
		[next[index], next[target]] = [next[target], next[index]];
		onchange(next);
	}
</script>

<div class="flex flex-col gap-3">
	<div class="flex flex-wrap gap-x-4 gap-y-2">
		{#each FACILITY_OPTIONS as option (option.value)}
			{@const checkboxId = `${inputId}-${option.value}`}
			<div class="flex items-center gap-2">
				<Checkbox
					id={checkboxId}
					checked={selected.includes(option.value)}
					disabled={disabled}
					aria-invalid={invalid}
					onCheckedChange={(checked) => toggle(option.value, checked === true)}
				/>
				<Label for={checkboxId} class="font-normal">{t(option.labelKey)}</Label>
			</div>
		{/each}
	</div>

	{#if selected.length > 0}
		<div class="flex flex-col gap-1">
			<span class="text-muted-foreground text-xs font-medium">
				{t("Web.Task.Field.FacilityOrder")}
			</span>
			<div class="flex flex-wrap gap-1.5">
				{#each selected as facility, index (`${facility}-${index}`)}
					<Badge variant="secondary" class="h-auto gap-0.5 py-0.5 pr-0.5">
						<span class="px-1">{labelFor(facility)}</span>
						<Button
							variant="ghost"
							size="icon-xs"
							disabled={disabled || index === 0}
							aria-label={t("TaskQueue.MoveUp")}
							title={t("TaskQueue.MoveUp")}
							onclick={() => moveAt(index, -1)}
						>
							<ChevronUpIcon />
						</Button>
						<Button
							variant="ghost"
							size="icon-xs"
							disabled={disabled || index === selected.length - 1}
							aria-label={t("TaskQueue.MoveDown")}
							title={t("TaskQueue.MoveDown")}
							onclick={() => moveAt(index, 1)}
						>
							<ChevronDownIcon />
						</Button>
						<Button
							variant="ghost"
							size="icon-xs"
							disabled={disabled}
							aria-label={t("Common.Delete")}
							title={t("Common.Delete")}
							onclick={() => removeAt(index)}
						>
							<XIcon />
						</Button>
					</Badge>
				{/each}
			</div>
		</div>
	{/if}
</div>
