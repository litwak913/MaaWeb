<script lang="ts">
	import { untrack } from "svelte";
	import { Input } from "$lib/components/ui/input/index.js";
	import * as Select from "$lib/components/ui/select/index.js";
	import { t } from "$lib/i18n/index.svelte.js";
	import {
		STAGE_GROUPS,
		STAGE_VALUES,
		stageOptionLabel,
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

	const CUSTOM_OPTION = "__custom__";
	const DEFAULT_OPTION = "__default__";

	function stageValue(current: unknown): string {
		return typeof current === "string" ? current : "";
	}

	function toSelectValue(stage: string): string {
		return stage === "" ? DEFAULT_OPTION : `stage:${stage}`;
	}

	function stageKey(current: unknown): string {
		if (current === undefined) {
			return "__undefined__";
		}
		return `s:${JSON.stringify(current)}`;
	}

	function isCustomStage(current: unknown): boolean {
		return (
			typeof current === "string" &&
			current !== "" &&
			!STAGE_VALUES.has(current)
		);
	}

	let customMode = $state(untrack(() => isCustomStage(value)));
	let syncedKey = $state(untrack(() => stageKey(value)));

	$effect(() => {
		const incomingKey = stageKey(value);
		if (incomingKey === untrack(() => syncedKey)) {
			return;
		}
		syncedKey = incomingKey;
		customMode = isCustomStage(value);
	});

	const selectValue = $derived(
		customMode || isCustomStage(value)
			? CUSTOM_OPTION
			: toSelectValue(stageValue(value)),
	);
	const customValue = $derived(typeof value === "string" ? value : "");
	const selectItems = $derived([
		{ value: DEFAULT_OPTION, label: t("TaskQueue.Stage.Label.Default") },
		{ value: CUSTOM_OPTION, label: t("Web.Task.Field.Custom") },
		...STAGE_GROUPS.flatMap((group) =>
			group.options.map((option) => ({
				value: toSelectValue(option.value),
				label: stageOptionLabel(option, t),
			})),
		),
	]);

	function handleSelect(next: unknown): void {
		if (disabled || typeof next !== "string") {
			return;
		}
		if (next === CUSTOM_OPTION) {
			customMode = true;
			syncedKey = stageKey(undefined);
			onchange(undefined);
			return;
		}
		if (next === DEFAULT_OPTION) {
			customMode = false;
			syncedKey = stageKey("");
			onchange("");
			return;
		}
		if (!next.startsWith("stage:")) {
			return;
		}
		const stage = next.slice("stage:".length);
		customMode = false;
		syncedKey = stageKey(stage);
		onchange(stage);
	}

	function handleCustomInput(raw: string): void {
		if (disabled) {
			return;
		}
		const trimmed = raw.trim();
		const next = trimmed === "" ? undefined : trimmed;
		syncedKey = stageKey(next);
		onchange(next);
	}
</script>

<div class="flex flex-col gap-2">
	<Select.Root
		type="single"
		value={selectValue}
		items={selectItems}
		onValueChange={handleSelect}
	>
		<Select.Trigger
			id={inputId}
			class="w-full"
			disabled={disabled}
			aria-invalid={invalid}
		>
			<Select.Value placeholder={t("Web.Task.Field.StagePlaceholder")} />
		</Select.Trigger>
		<Select.Content>
			<Select.Group>
				<Select.Item
					value={DEFAULT_OPTION}
					label={t("TaskQueue.Stage.Label.Default")}
				/>
				<Select.Item value={CUSTOM_OPTION} label={t("Web.Task.Field.Custom")} />
			</Select.Group>
			{#each STAGE_GROUPS as group (group.labelKey)}
				<Select.Group>
					<Select.GroupHeading>{t(group.labelKey)}</Select.GroupHeading>
					{#each group.options as option (option.value)}
						<Select.Item
							value={toSelectValue(option.value)}
							label={stageOptionLabel(option, t)}
						/>
					{/each}
				</Select.Group>
			{/each}
		</Select.Content>
	</Select.Root>

	{#if customMode || isCustomStage(value)}
		<Input
			id={`${inputId}-custom`}
			value={customValue}
			placeholder={t("Web.Task.Field.CustomStagePlaceholder")}
			aria-label={t("Web.Task.Field.CustomStage")}
			disabled={disabled}
			aria-invalid={invalid}
			oninput={(event) => handleCustomInput(event.currentTarget.value)}
		/>
	{/if}
</div>
