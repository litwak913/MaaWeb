<script lang="ts">
	import { Checkbox } from "$lib/components/ui/checkbox/index.js";
	import { Label } from "$lib/components/ui/label/index.js";
	import { t } from "$lib/i18n/index.svelte.js";
	import { RECRUIT_STAR_LEVELS } from "$lib/tasks/param-schema.js";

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
			? value.filter(
					(item): item is number =>
						typeof item === "number" && Number.isFinite(item),
				)
			: [],
	);

	function toggle(level: number, checked: boolean): void {
		if (disabled) {
			return;
		}
		const next = selected.filter((item) => item !== level);
		if (checked) {
			next.push(level);
		}
		next.sort((left, right) => left - right);
		onchange([...new Set(next)]);
	}
</script>

<div class="flex flex-wrap gap-x-4 gap-y-2">
	{#each RECRUIT_STAR_LEVELS as level (level)}
		{@const checkboxId = `${inputId}-${level}`}
		<div class="flex items-center gap-2">
			<Checkbox
				id={checkboxId}
				checked={selected.includes(level)}
				disabled={disabled}
				aria-invalid={invalid}
				onCheckedChange={(checked) => toggle(level, checked === true)}
			/>
			<Label for={checkboxId} class="font-normal">
				{t("Web.Task.Field.StarLevel", { level })}
			</Label>
		</div>
	{/each}
</div>
