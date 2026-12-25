<script lang="ts">
	import * as Select from "$lib/components/ui/select/index.js";
	import { t } from "$lib/i18n/index.svelte.js";
	import {
		ROGUELIKE_DIFFICULTY_MAX_SENTINEL,
		ROGUELIKE_THEME_MAX_DIFFICULTY,
	} from "$lib/tasks/param-layout.js";
	import { enumValueKey } from "$lib/tasks/param-schema.js";

	let {
		value,
		defaultValue,
		theme,
		disabled,
		inputId,
		invalid,
		onchange,
	}: {
		value: unknown;
		defaultValue: unknown;
		theme: string;
		disabled: boolean;
		inputId: string;
		invalid: boolean;
		onchange: (value: unknown) => void;
	} = $props();

	interface DifficultyOption {
		value: number;
		label: string;
	}

	const effectiveValue = $derived(
		typeof value === "number" && Number.isFinite(value)
			? value
			: typeof defaultValue === "number" && Number.isFinite(defaultValue)
				? defaultValue
				: -1,
	);

	const options = $derived.by<DifficultyOption[]>(() => {
		const max = ROGUELIKE_THEME_MAX_DIFFICULTY[theme] ?? 20;
		const list: DifficultyOption[] = [
			{ value: -1, label: t("Web.Task.Field.DifficultyNotSwitch") },
			{
				value: ROGUELIKE_DIFFICULTY_MAX_SENTINEL,
				label: t("Web.Task.Field.DifficultyMax", { max }),
			},
		];
		for (let difficulty = max; difficulty >= 0; difficulty -= 1) {
			list.push({
				value: difficulty,
				label:
					difficulty === 0
						? t("Web.Task.Field.DifficultyMin")
						: String(difficulty),
			});
		}
		const current = effectiveValue;
		if (!list.some((option) => option.value === current)) {
			list.push({ value: current, label: String(current) });
		}
		return list;
	});

	const items = $derived(
		options.map((option) => ({
			value: enumValueKey(option.value),
			label: option.label,
		})),
	);
	const selectValue = $derived(enumValueKey(effectiveValue));

	function handleSelect(next: unknown): void {
		if (disabled || typeof next !== "string") {
			return;
		}
		const matched = options.find((option) => enumValueKey(option.value) === next);
		if (matched !== undefined) {
			onchange(matched.value);
		}
	}
</script>

<Select.Root
	type="single"
	value={selectValue}
	items={items}
	onValueChange={handleSelect}
>
	<Select.Trigger
		id={inputId}
		class="w-full"
		{disabled}
		aria-invalid={invalid}
	>
		<Select.Value placeholder={t("Web.Task.Field.SelectPlaceholder")} />
	</Select.Trigger>
	<Select.Content>
		<Select.Group>
			{#each options as option (option.value)}
				<Select.Item value={enumValueKey(option.value)} label={option.label} />
			{/each}
		</Select.Group>
	</Select.Content>
</Select.Root>
