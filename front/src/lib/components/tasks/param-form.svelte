<script lang="ts">
	import * as Alert from "$lib/components/ui/alert/index.js";
	import { Badge } from "$lib/components/ui/badge/index.js";
	import * as Card from "$lib/components/ui/card/index.js";
	import * as Collapsible from "$lib/components/ui/collapsible/index.js";
	import * as Empty from "$lib/components/ui/empty/index.js";
	import * as Field from "$lib/components/ui/field/index.js";
	import ChevronDownIcon from "@lucide/svelte/icons/chevron-down";
	import ChevronRightIcon from "@lucide/svelte/icons/chevron-right";
	import LockIcon from "@lucide/svelte/icons/lock";
	import type { FieldDescriptor } from "$lib/api/types.js";
	import { tasksSession } from "$lib/api/tasks.svelte.js";
	import { t, type MessageKey } from "$lib/i18n/index.svelte.js";
	import {
		createFieldRuleContext,
		fieldGroup,
		isFieldDisabled,
		isFieldVisible,
	} from "$lib/tasks/param-layout.js";
	import { validateTaskEntry } from "$lib/tasks/param-schema.js";
	import { setParamDraftError } from "$lib/tasks/param-form-status.svelte.js";
	import ParamField from "./param-field.svelte";
	import RawParamsEditor from "./raw-params-editor.svelte";

	const entry = $derived(tasksSession.selectedEntry);
	const entryIndex = $derived(tasksSession.selectedIndex);
	const descriptor = $derived(entry ? tasksSession.descriptorFor(entry.type) : undefined);
	const title = $derived(
		entry
			? descriptor
				? t(descriptor.label_key as MessageKey)
				: entry.type
			: t("TaskQueue.TaskSettings"),
	);

	const isRawJson = $derived(descriptor ? descriptor.fields.length === 0 : entry !== null);
	const runtimeLocked = $derived(
		tasksSession.running && (!descriptor || !descriptor.runtime_params_supported),
	);
	const runtimeEditableHint = $derived(
		tasksSession.running && !runtimeLocked && descriptor !== undefined,
	);

	const issues = $derived(
		descriptor && entry ? validateTaskEntry(descriptor, entry.params) : [],
	);
	const issueByField = $derived(
		new Map(issues.map((issue) => [issue.field, issue.reason] as const)),
	);
	const ruleContext = $derived(
		entry && descriptor ? createFieldRuleContext(entry.params, descriptor.fields) : null,
	);

	interface DisplayField {
		field: FieldDescriptor;
		group: "basic" | "advanced";
		visible: boolean;
		disabled: boolean;
		issue: MessageKey | null;
	}

	const basicFields = $derived.by<DisplayField[]>(() => {
		if (!entry || !descriptor || !ruleContext) {
			return [];
		}
		return descriptor.fields
			.map((field) => {
				const visible = isFieldVisible(entry.type, field.name, ruleContext);
				const issue = issueByField.get(field.name) ?? null;
				return {
					field,
					group: fieldGroup(entry.type, field.name),
					visible,
					disabled: isFieldDisabled(entry.type, field.name, ruleContext),
					issue,
				};
			})
			.filter(
				(row) =>
					row.group === "basic" &&
					(row.visible || row.issue !== null),
			);
	});

	const advancedFields = $derived.by<DisplayField[]>(() => {
		if (!entry || !descriptor || !ruleContext) {
			return [];
		}
		return descriptor.fields
			.map((field) => {
				const visible = isFieldVisible(entry.type, field.name, ruleContext);
				const issue = issueByField.get(field.name) ?? null;
				return {
					field,
					group: fieldGroup(entry.type, field.name),
					visible,
					disabled: isFieldDisabled(entry.type, field.name, ruleContext),
					issue,
				};
			})
			.filter(
				(row) =>
					row.group === "advanced" &&
					(row.visible || row.issue !== null),
			);
	});

	// 当前选中条目的本地草稿错误（数字未完成输入 / JSON 解析失败等），由 ParamField 上报
	let draftErrors = $state<Record<string, MessageKey>>({});
	const contextKey = $derived(
		entry && entryIndex !== null ? `${entryIndex}:${entry.type}` : null,
	);
	let syncedContext: string | null = null;
	let advancedOpen = $state(false);
	let rawJsonOpen = $state(false);

	$effect(() => {
		const key = contextKey;
		if (key !== syncedContext) {
			syncedContext = key;
			draftErrors = {};
			advancedOpen = false;
			rawJsonOpen = false;
		}
	});

	// 被规则隐藏但存在校验错误的字段会强制显示（高级区内时自动展开）
	$effect(() => {
		if (advancedFields.some((row) => row.issue !== null)) {
			advancedOpen = true;
		}
	});

	function reportDraftError(field: string, error: MessageKey | null): void {
		if (error === null) {
			if (!(field in draftErrors)) {
				return;
			}
			const next = { ...draftErrors };
			delete next[field];
			draftErrors = next;
			return;
		}
		if (draftErrors[field] === error) {
			return;
		}
		draftErrors = { ...draftErrors, [field]: error };
	}

	function handleFieldDraftError(fieldName: string, error: MessageKey | null): void {
		reportDraftError(fieldName, error);
	}

	function handleRawDraftError(error: MessageKey | null): void {
		reportDraftError("__raw__", error);
	}

	function updateParam(fieldName: string, value: unknown): void {
		const index = tasksSession.selectedIndex;
		if (index === null) {
			return;
		}
		tasksSession.setParam(index, fieldName, value);
	}

	function updateRawParams(params: Record<string, unknown>): void {
		const index = tasksSession.selectedIndex;
		if (index === null) {
			return;
		}
		tasksSession.setParams(index, params);
	}

	const firstDraftError = $derived(Object.values(draftErrors)[0] ?? null);

	$effect(() => {
		setParamDraftError(entry ? firstDraftError : null);
	});

	$effect(() => () => setParamDraftError(null));
</script>

<Card.Root class="flex h-full min-h-0 flex-col">
	<Card.Header>
		<Card.Title>{title}</Card.Title>
		{#if entry}
			<Card.Description>
				<span class="font-mono">{entry.type}</span>
				{#if descriptor && descriptor.fields.length === 0}
					<Badge variant="outline" class="ml-2">{t("Web.Tasks.JsonAdvanced")}</Badge>
				{/if}
			</Card.Description>
		{/if}
	</Card.Header>

	<Card.Content class="min-h-0 flex-1 overflow-y-auto">
		{#if !tasksSession.loaded}
			<p class="text-muted-foreground text-sm">{t("Web.Tasks.Loading")}</p>
		{:else if !entry}
			<Empty.Root>
				<Empty.Header>
					<Empty.Title>{t("Web.Tasks.SelectTask")}</Empty.Title>
				</Empty.Header>
			</Empty.Root>
		{:else}
			<div class="flex flex-col gap-4">
				{#if runtimeLocked}
					<Alert.Root>
						<LockIcon />
						<Alert.Title>{t("Web.Tasks.RuntimeLockedTitle")}</Alert.Title>
						<Alert.Description>
							{t("Web.Tasks.RuntimeUnsupportedHint")}
						</Alert.Description>
					</Alert.Root>
				{:else if runtimeEditableHint}
					<p class="text-muted-foreground text-xs">
						{t("Web.Tasks.RuntimeEditableHint")}
					</p>
				{/if}

				{#if isRawJson}
					{#key contextKey}
						<RawParamsEditor
							entryType={entry.type}
							params={entry.params}
							disabled={runtimeLocked}
							onchange={updateRawParams}
							onDraftError={handleRawDraftError}
						/>
					{/key}
				{:else if descriptor && ruleContext}
					{#key contextKey}
						{#if basicFields.length > 0}
							<Field.FieldGroup>
								{#each basicFields as row (row.field.name)}
									<ParamField
										entryIndex={entryIndex ?? 0}
										taskType={entry.type}
										field={row.field}
										value={entry.params[row.field.name]}
										disabled={runtimeLocked ||
											(tasksSession.running && !row.field.runtime_editable) ||
											row.disabled}
										nextRunHint={tasksSession.running &&
											!runtimeLocked &&
											!row.field.runtime_editable}
										errorKey={row.issue}
										{ruleContext}
										onchange={(next) => updateParam(row.field.name, next)}
										onDraftError={(error) =>
											handleFieldDraftError(row.field.name, error)}
									/>
								{/each}
							</Field.FieldGroup>
						{/if}

						{#if advancedFields.length > 0}
							<Collapsible.Root bind:open={advancedOpen}>
								<Collapsible.Trigger
									class="hover:bg-muted/50 flex w-full items-center gap-1.5 rounded-md border px-2 py-1.5 text-left text-sm font-medium transition-colors"
								>
									{#if advancedOpen}
										<ChevronDownIcon class="size-4" />
									{:else}
										<ChevronRightIcon class="size-4" />
									{/if}
									{t("TaskQueue.AdvancedSettings")}
									<span class="text-muted-foreground text-xs font-normal">
										{advancedFields.length}
									</span>
								</Collapsible.Trigger>
								<Collapsible.Content class="pt-3">
									<Field.FieldGroup>
										{#each advancedFields as row (row.field.name)}
											<ParamField
												entryIndex={entryIndex ?? 0}
												taskType={entry.type}
												field={row.field}
												value={entry.params[row.field.name]}
												disabled={runtimeLocked ||
													(tasksSession.running && !row.field.runtime_editable) ||
													row.disabled}
												nextRunHint={tasksSession.running &&
													!runtimeLocked &&
													!row.field.runtime_editable}
												errorKey={row.issue}
												{ruleContext}
												onchange={(next) => updateParam(row.field.name, next)}
												onDraftError={(error) =>
													handleFieldDraftError(row.field.name, error)}
											/>
										{/each}
									</Field.FieldGroup>
								</Collapsible.Content>
							</Collapsible.Root>
						{/if}

						<Collapsible.Root bind:open={rawJsonOpen}>
							<Collapsible.Trigger
								class="hover:bg-muted/50 flex w-full items-center gap-1.5 rounded-md border px-2 py-1.5 text-left text-sm font-medium transition-colors"
							>
								{#if rawJsonOpen}
									<ChevronDownIcon class="size-4" />
								{:else}
									<ChevronRightIcon class="size-4" />
								{/if}
								{t("Web.Tasks.RawJsonAdvanced")}
							</Collapsible.Trigger>
							<Collapsible.Content class="pt-3">
								{#if rawJsonOpen}
									<RawParamsEditor
										entryType={entry.type}
										params={entry.params}
										disabled={runtimeLocked}
										onchange={updateRawParams}
										onDraftError={handleRawDraftError}
									/>
								{/if}
							</Collapsible.Content>
						</Collapsible.Root>
					{/key}
				{/if}
			</div>
		{/if}
	</Card.Content>
</Card.Root>
