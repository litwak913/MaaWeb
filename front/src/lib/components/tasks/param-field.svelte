<script lang="ts">
	import type { Component } from "svelte";
	import * as Field from "$lib/components/ui/field/index.js";
	import { Input } from "$lib/components/ui/input/index.js";
	import * as Select from "$lib/components/ui/select/index.js";
	import { Switch } from "$lib/components/ui/switch/index.js";
	import type { FieldDescriptor } from "$lib/api/types.js";
	import { t, type MessageKey } from "$lib/i18n/index.svelte.js";
	import {
		enumValueKey,
		enumValueLabel,
		fieldLabelKey,
		fieldPlaceholderKey,
	} from "$lib/tasks/param-schema.js";
	import ParamFacilityField from "./param-facility-field.svelte";
	import ParamJsonField from "./param-json-field.svelte";
	import ParamNumberField from "./param-number-field.svelte";
	import ParamStageField from "./param-stage-field.svelte";
	import ParamStarsField from "./param-stars-field.svelte";
	import ParamStringArrayField from "./param-string-array-field.svelte";

	interface SpecializedProps {
		value: unknown;
		disabled: boolean;
		inputId: string;
		invalid: boolean;
		onchange: (value: unknown) => void;
	}

	/** 特化渲染器注册表：`(type, field)` 键；未注册字段走通用控件 */
	const SPECIALIZED_RENDERERS: Record<string, Component<SpecializedProps>> = {
		"Fight.stage": ParamStageField,
		"Infrast.facility": ParamFacilityField,
		"Recruit.select": ParamStarsField,
		"Recruit.confirm": ParamStarsField,
	};

	let {
		entryIndex,
		taskType,
		field,
		value,
		disabled,
		nextRunHint,
		errorKey,
		onchange,
		onDraftError,
	}: {
		entryIndex: number;
		taskType: string;
		field: FieldDescriptor;
		value: unknown;
		disabled: boolean;
		nextRunHint: boolean;
		errorKey: MessageKey | null;
		onchange: (value: unknown) => void;
		onDraftError: (error: MessageKey | null) => void;
	} = $props();

	let draftError = $state<MessageKey | null>(null);

	function handleDraftError(error: MessageKey | null): void {
		draftError = error;
		onDraftError(error);
	}

	$effect(() => () => onDraftError(null));

	const specializedKey = $derived(`${taskType}.${field.name}`);
	const Specialized = $derived(SPECIALIZED_RENDERERS[specializedKey]);
	const labelKey = $derived(fieldLabelKey(taskType, field.name));
	const label = $derived(labelKey ? t(labelKey) : field.name);
	const displayError = $derived(draftError ?? errorKey);
	const inputId = $derived(`task-field-${entryIndex}-${taskType}-${field.name}`);
	const placeholderKey = $derived(fieldPlaceholderKey(taskType, field.name));
	const isGroupControl = $derived(
		(field.kind === "string_array" && !Specialized) ||
			specializedKey === "Infrast.facility" ||
			specializedKey === "Recruit.select" ||
			specializedKey === "Recruit.confirm",
	);
	const labelFor = $derived(isGroupControl ? undefined : inputId);
	const isBool = $derived(!Specialized && field.kind === "bool");

	const hint = $derived.by<string | null>(() => {
		if (specializedKey === "Fight.stage") {
			return t("Web.Task.Field.StageHint");
		}
		if (specializedKey === "Infrast.facility") {
			return t("Web.Task.Field.FacilityHint");
		}
		if (specializedKey === "Recruit.select" || specializedKey === "Recruit.confirm") {
			return t("Web.Task.Field.StarHint");
		}
		if (field.kind === "json") {
			return t("Web.Task.Field.JsonHint");
		}
		if (field.kind === "string_array") {
			return t("Web.Task.Field.StringArrayHint");
		}
		if (field.kind === "int" || field.kind === "number") {
			if (field.min !== undefined && field.max !== undefined) {
				return t("Web.Task.Field.RangeBoth", { min: field.min, max: field.max });
			}
			if (field.min !== undefined) {
				return t("Web.Task.Field.RangeMin", { min: field.min });
			}
			if (field.max !== undefined) {
				return t("Web.Task.Field.RangeMax", { max: field.max });
			}
		}
		return null;
	});

	const enumOptions = $derived(field.values ?? []);
	const enumItems = $derived(
		enumOptions.map((option) => ({
			value: enumValueKey(option),
			label: enumValueLabel(taskType, field.name, option, t),
		})),
	);
	const enumCurrent = $derived.by<string | undefined>(() => {
		const source = value === undefined ? field.default : value;
		const matched = enumOptions.find(
			(option) => enumValueKey(option) === enumValueKey(source),
		);
		return matched === undefined ? undefined : enumValueKey(matched);
	});

	function handleEnumSelect(next: unknown): void {
		if (disabled || typeof next !== "string") {
			return;
		}
		const matched = enumOptions.find(
			(option) => enumValueKey(option) === next,
		);
		if (matched !== undefined) {
			onchange(matched);
		}
	}

	const textValue = $derived(
		typeof value === "string"
			? value
			: value === undefined
				? ""
				: (JSON.stringify(value) ?? ""),
	);
	const stringPlaceholder = $derived(
		placeholderKey
			? t(placeholderKey)
			: value === undefined &&
				  typeof field.default === "string" &&
				  field.default !== ""
				? field.default
				: undefined,
	);
	const boolValue = $derived(
		typeof value === "boolean"
			? value
			: typeof field.default === "boolean"
				? field.default
				: false,
	);
</script>

<Field.Field data-invalid={displayError !== null} data-disabled={disabled}>
	{#if isBool}
		<div class="flex items-center justify-between gap-2">
			<Field.FieldLabel for={inputId}>
				{label}
				{#if field.required}
					<span class="text-destructive" aria-hidden="true">*</span>
				{/if}
			</Field.FieldLabel>
			<Switch
				id={inputId}
				checked={boolValue}
				disabled={disabled}
				aria-invalid={displayError !== null}
				onCheckedChange={(checked) => onchange(checked === true)}
			/>
		</div>
	{:else}
		<Field.FieldLabel for={labelFor}>
			{label}
			{#if field.required}
				<span class="text-destructive" aria-hidden="true">*</span>
			{/if}
		</Field.FieldLabel>

		{#if Specialized}
			<Specialized
				{value}
				{disabled}
				{inputId}
				invalid={displayError !== null}
				{onchange}
			/>
		{:else if field.kind === "enum"}
			<Select.Root
				type="single"
				value={enumCurrent}
				items={enumItems}
				onValueChange={handleEnumSelect}
			>
				<Select.Trigger
					id={inputId}
					class="w-full"
					disabled={disabled}
					aria-invalid={displayError !== null}
				>
					<Select.Value placeholder={t("Web.Task.Field.SelectPlaceholder")} />
				</Select.Trigger>
				<Select.Content>
					<Select.Group>
						{#each enumOptions as option (enumValueKey(option))}
							{@const optionLabel = enumValueLabel(taskType, field.name, option, t)}
							<Select.Item value={enumValueKey(option)} label={optionLabel} />
						{/each}
					</Select.Group>
				</Select.Content>
			</Select.Root>
		{:else if field.kind === "int" || field.kind === "number"}
			<ParamNumberField
				{field}
				{value}
				{disabled}
				{inputId}
				invalid={displayError !== null}
				{onchange}
				onDraftError={handleDraftError}
			/>
		{:else if field.kind === "string_array"}
			<ParamStringArrayField
				{value}
				{disabled}
				{inputId}
				invalid={displayError !== null}
				{onchange}
			/>
		{:else if field.kind === "json"}
			<ParamJsonField
				{field}
				{value}
				{disabled}
				{inputId}
				invalid={displayError !== null}
				{onchange}
				onDraftError={handleDraftError}
			/>
		{:else}
			<Input
				id={inputId}
				value={textValue}
				placeholder={stringPlaceholder}
				disabled={disabled}
				aria-invalid={displayError !== null}
				oninput={(event) => onchange(event.currentTarget.value)}
			/>
		{/if}
	{/if}

	{#if displayError}
		<Field.FieldError>{t(displayError)}</Field.FieldError>
	{/if}
	{#if nextRunHint}
		<Field.FieldDescription>
			{t("Web.Task.Field.TakesEffectNextRun")}
		</Field.FieldDescription>
	{/if}
	{#if hint}
		<Field.FieldDescription>{hint}</Field.FieldDescription>
	{/if}
</Field.Field>
