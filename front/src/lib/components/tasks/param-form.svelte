<script lang="ts">
	import * as Alert from '$lib/components/ui/alert/index.js';
	import { Badge } from '$lib/components/ui/badge/index.js';
	import { Button } from '$lib/components/ui/button/index.js';
	import * as Card from '$lib/components/ui/card/index.js';
	import * as Collapsible from '$lib/components/ui/collapsible/index.js';
	import * as Empty from '$lib/components/ui/empty/index.js';
	import * as Field from '$lib/components/ui/field/index.js';
	import * as Tabs from '$lib/components/ui/tabs/index.js';
	import ChevronDownIcon from '@lucide/svelte/icons/chevron-down';
	import ChevronRightIcon from '@lucide/svelte/icons/chevron-right';
	import LockIcon from '@lucide/svelte/icons/lock';
	import TriangleAlertIcon from '@lucide/svelte/icons/triangle-alert';
	import type { FieldDescriptor, TaskEntry } from '$lib/api/types.js';
	import { infrastPlans } from '$lib/api/infrast-plans.svelte.js';
	import { tasksSession } from '$lib/api/tasks.svelte.js';
	import { t, type MessageKey } from '$lib/i18n/index.svelte.js';
	import {
		createFieldRuleContext,
		fieldGroup,
		isFieldDisabled,
		isFieldVisible,
		type FieldRuleContext
	} from '$lib/tasks/param-layout.js';
	import { fieldLabelKey, validateTaskEntry } from '$lib/tasks/param-schema.js';
	import { validateInfrastEntry } from '$lib/tasks/infrast-params.js';
	import { setParamDraftError } from '$lib/tasks/param-form-status.svelte.js';
	import FightForm from './fight-form.svelte';
	import InfrastForm from './infrast-form.svelte';
	import ParamField from './param-field.svelte';
	import ParamRecruitExpedite from './param-recruit-expedite.svelte';
	import ParamStarsField from './param-stars-field.svelte';
	import StartupForm from './startup-form.svelte';
	import RawParamsEditor from './raw-params-editor.svelte';

	const entry = $derived(tasksSession.selectedEntry);
	const entryIndex = $derived(tasksSession.selectedIndex);
	const descriptor = $derived(entry ? tasksSession.descriptorFor(entry.type) : undefined);
	const title = $derived(
		entry
			? descriptor
				? t(descriptor.label_key as MessageKey)
				: entry.type
			: t('TaskQueue.TaskSettings')
	);

	const isRawJson = $derived(descriptor ? descriptor.fields.length === 0 : entry !== null);
	/** 未在 daemon 注册的类型：只读展示 + 移除入口，不提供参数编辑。 */
	const unsupported = $derived(tasksSession.isUnsupportedEntry(entry));
	const unsupportedParams = $derived(
		unsupported && entry ? (JSON.stringify(entry.params, null, 2) ?? '{}') : ''
	);
	const runtimeLocked = $derived(
		tasksSession.running && (!descriptor || !descriptor.runtime_params_supported)
	);
	const runtimeEditableHint = $derived(
		tasksSession.running && !runtimeLocked && descriptor !== undefined
	);

	const issues = $derived.by(() => {
		if (!descriptor || !entry) return [];
		return entry.type === 'Infrast'
			? validateInfrastEntry(descriptor, entry, infrastPlans.catalog)
			: validateTaskEntry(descriptor, entry.params);
	});
	const issueByField = $derived(
		new Map(issues.map((issue) => [issue.field, issue.reason] as const))
	);

	function issueFieldLabel(taskType: string, field: string): string {
		const key = fieldLabelKey(taskType, field);
		return key ? t(key) : field;
	}
	const ruleContext = $derived(
		entry && descriptor ? createFieldRuleContext(entry.params, descriptor.fields) : null
	);

	interface DisplayField {
		field: FieldDescriptor;
		group: 'basic' | 'advanced';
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
					issue
				};
			})
			.filter((row) => row.group === 'basic' && (row.visible || row.issue !== null));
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
					issue
				};
			})
			.filter((row) => row.group === 'advanced' && (row.visible || row.issue !== null));
	});

	// 当前选中条目的本地草稿错误（数字未完成输入 / JSON 解析失败等），由 ParamField 上报
	let draftErrors = $state<Record<string, MessageKey>>({});
	const contextKey = $derived(entry && entryIndex !== null ? `${entryIndex}:${entry.type}` : null);
	let syncedContext: string | null = null;
	let activeTab = $state('basic');
	let rawJsonOpen = $state(false);

	const hasBasic = $derived(basicFields.length > 0);
	const hasAdvanced = $derived(advancedFields.length > 0);
	const rawDraftError = $derived('__raw__' in draftErrors);
	const basicErrorCount = $derived.by(() => {
		let count = basicFields.filter(
			(row) => row.issue !== null || row.field.name in draftErrors
		).length;
		if (!hasAdvanced && rawDraftError) {
			count += 1;
		}
		return count;
	});
	const advancedErrorCount = $derived.by(() => {
		let count = advancedFields.filter(
			(row) => row.issue !== null || row.field.name in draftErrors
		).length;
		if (hasAdvanced && rawDraftError) {
			count += 1;
		}
		return count;
	});

	let lastBasicIssue = false;
	let lastAdvancedIssue = false;

	$effect(() => {
		const key = contextKey;
		if (key !== syncedContext) {
			syncedContext = key;
			draftErrors = {};
			activeTab = 'basic';
			rawJsonOpen = false;
			lastBasicIssue = false;
			lastAdvancedIssue = false;
		}

		// 校验错误出现在另一分区时自动切过去（仅在新出现错误时，避免打断手动切换）
		const basicHasIssue = basicFields.some((row) => row.issue !== null);
		const advancedHasIssue = advancedFields.some((row) => row.issue !== null);
		if (basicHasIssue && !lastBasicIssue) {
			activeTab = 'basic';
		} else if (advancedHasIssue && !lastAdvancedIssue && hasAdvanced && !basicHasIssue) {
			activeTab = 'advanced';
		}
		lastBasicIssue = basicHasIssue;
		lastAdvancedIssue = advancedHasIssue;
	});

	// 当前分区无可展示字段时回落到另一分区（如联动规则隐藏了某分区全部字段）
	$effect(() => {
		if (activeTab === 'advanced' && !hasAdvanced) {
			activeTab = 'basic';
		} else if (activeTab === 'basic' && !hasBasic && hasAdvanced) {
			activeTab = 'advanced';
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
		reportDraftError('__raw__', error);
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

	function removeSelected(): void {
		const index = tasksSession.selectedIndex;
		if (index === null) {
			return;
		}
		tasksSession.removeTask(index);
	}

	const firstDraftError = $derived(Object.values(draftErrors)[0] ?? null);

	$effect(() => {
		setParamDraftError(entry ? firstDraftError : null);
	});

	$effect(() => () => setParamDraftError(null));
</script>

{#snippet fieldRows(
	rows: DisplayField[],
	task: TaskEntry,
	index: number,
	running: boolean,
	locked: boolean,
	ctx: FieldRuleContext
)}
	<Field.FieldGroup>
		{#each rows as row (row.field.name)}
			{@const disabled = locked || (running && !row.field.runtime_editable) || row.disabled}
			{#if task.type === 'Recruit' && ['select', 'confirm', 'recruitment_time'].includes(row.field.name)}
				{#if row.field.name === 'recruitment_time'}
					<ParamStarsField
						entry={task}
						{disabled}
						errorKey={row.issue ?? issueByField.get('select') ?? issueByField.get('confirm')}
						onchange={(next: TaskEntry) => tasksSession.setRecruitOptions(index, next)}
					/>
				{/if}
			{:else}
				<ParamField
					entryIndex={index}
					entry={task}
					field={row.field}
					value={task.params[row.field.name]}
					{disabled}
					nextRunHint={running && !locked && !row.field.runtime_editable}
					errorKey={row.issue}
					ruleContext={ctx}
					onchange={(next) => updateParam(row.field.name, next)}
					onRecruitChange={(next: TaskEntry) => tasksSession.setRecruitOptions(index, next)}
					onDraftError={(error: MessageKey | null) => handleFieldDraftError(row.field.name, error)}
				/>
			{/if}
		{/each}
	</Field.FieldGroup>
{/snippet}

{#snippet rawJsonSection(taskType: string, params: Record<string, unknown>, locked: boolean)}
	<Collapsible.Root bind:open={rawJsonOpen}>
		<Collapsible.Trigger
			class="flex w-full items-center gap-1.5 rounded-md border px-2 py-1.5 text-left text-sm font-medium transition-colors hover:bg-muted/50"
		>
			{#if rawJsonOpen}
				<ChevronDownIcon class="size-4" />
			{:else}
				<ChevronRightIcon class="size-4" />
			{/if}
			{t('Web.Tasks.RawJsonAdvanced')}
		</Collapsible.Trigger>
		<Collapsible.Content class="pt-3">
			{#if rawJsonOpen}
				<RawParamsEditor
					entryType={taskType}
					{params}
					disabled={locked}
					onchange={updateRawParams}
					onDraftError={handleRawDraftError}
				/>
			{/if}
		</Collapsible.Content>
	</Collapsible.Root>
{/snippet}

<Card.Root class="flex h-full min-h-0 flex-col">
	<Card.Header>
		<Card.Title>{title}</Card.Title>
		{#if entry}
			<Card.Description>
				<span class="font-mono">{entry.type}</span>
				{#if unsupported}
					<Badge variant="outline" class="ml-2">{t('Web.Tasks.UnsupportedBadge')}</Badge>
				{:else if descriptor && descriptor.fields.length === 0}
					<Badge variant="outline" class="ml-2">{t('Web.Tasks.JsonAdvanced')}</Badge>
				{/if}
			</Card.Description>
		{/if}
	</Card.Header>

	<Card.Content class="min-h-0 flex-1 overflow-y-auto">
		{#if !tasksSession.loaded}
			<p class="text-sm text-muted-foreground">{t('Web.Tasks.Loading')}</p>
		{:else if !entry}
			<Empty.Root>
				<Empty.Header>
					<Empty.Title>{t('Web.Tasks.SelectTask')}</Empty.Title>
				</Empty.Header>
			</Empty.Root>
		{:else}
			<div class="flex flex-col gap-4">
				{#if !unsupported && runtimeLocked}
					<Alert.Root>
						<LockIcon />
						<Alert.Title>{t('Web.Tasks.RuntimeLockedTitle')}</Alert.Title>
						<Alert.Description>
							{t('Web.Tasks.RuntimeUnsupportedHint')}
						</Alert.Description>
					</Alert.Root>
				{:else if !unsupported && runtimeEditableHint}
					<p class="text-xs text-muted-foreground">
						{t('Web.Tasks.RuntimeEditableHint')}
					</p>
				{/if}

				{#if (entry.type === 'Fight' || entry.type === 'Infrast') && issues.length}
					{#each issues as issue (issue.field)}<Field.FieldError>
							{issueFieldLabel(entry.type, issue.field)} · {t(issue.reason)}
						</Field.FieldError>{/each}
				{/if}
				{#if unsupported}
					<Alert.Root>
						<TriangleAlertIcon />
						<Alert.Title>{t('Web.Tasks.UnsupportedEntryTitle')}</Alert.Title>
						<Alert.Description>
							{t('Web.Tasks.UnsupportedEntryDescription', { type: entry.type })}
						</Alert.Description>
						<Alert.Action>
							<Button
								variant="outline"
								size="sm"
								disabled={tasksSession.running}
								onclick={removeSelected}
							>
								{t('Web.Tasks.UnsupportedRemove')}
							</Button>
						</Alert.Action>
					</Alert.Root>
					<pre
						class="max-h-64 overflow-auto rounded-md border bg-muted/40 p-2 font-mono text-xs break-all whitespace-pre-wrap">{unsupportedParams}</pre>
				{:else if isRawJson}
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
						<Tabs.Root bind:value={activeTab} class="gap-3">
							<Tabs.List class="grid w-full grid-cols-2">
								<Tabs.Trigger value="basic" disabled={!hasBasic}>
									{t('TaskQueue.GeneralSettings')}
									{#if basicErrorCount > 0}
										<Badge variant="destructive" class="h-4 min-w-4 px-1 text-[10px]">
											{basicErrorCount}
										</Badge>
									{/if}
								</Tabs.Trigger>
								<Tabs.Trigger value="advanced" disabled={!hasAdvanced}>
									{t('TaskQueue.AdvancedSettings')}
									{#if advancedErrorCount > 0}
										<Badge variant="destructive" class="h-4 min-w-4 px-1 text-[10px]">
											{advancedErrorCount}
										</Badge>
									{/if}
								</Tabs.Trigger>
							</Tabs.List>

							<Tabs.Content value="basic">
								<div class="flex flex-col gap-4">
									{#if entry.type === 'Fight'}
										<FightForm {entry} running={tasksSession.running} onError={reportDraftError} />
									{:else if entry.type === 'Infrast'}
										<InfrastForm {entry} running={tasksSession.running} issues={issueByField} />
									{:else if entry.type === 'StartUp'}
										<StartupForm
											entryIndex={entryIndex ?? 0}
											{entry}
											running={tasksSession.running}
											{runtimeLocked}
											issues={issueByField}
										/>
									{:else if entry.type === 'Recruit'}
										<!-- 加急许可不落盘：按上游顺序插在「最大招募次数」与星级之间。 -->
										{@render fieldRows(
											basicFields.filter((row) => row.field.name === 'times'),
											entry,
											entryIndex ?? 0,
											tasksSession.running,
											runtimeLocked,
											ruleContext
										)}
										<ParamRecruitExpedite {entry} running={tasksSession.running} />
										{@render fieldRows(
											basicFields.filter((row) => row.field.name !== 'times'),
											entry,
											entryIndex ?? 0,
											tasksSession.running,
											runtimeLocked,
											ruleContext
										)}
									{:else if hasBasic}
										{@render fieldRows(
											basicFields,
											entry,
											entryIndex ?? 0,
											tasksSession.running,
											runtimeLocked,
											ruleContext
										)}
									{/if}
									{#if !hasAdvanced}
										{@render rawJsonSection(
											entry.type,
											entry.params,
											runtimeLocked || (entry.type === 'Fight' && tasksSession.running)
										)}
									{/if}
								</div>
							</Tabs.Content>

							<Tabs.Content value="advanced">
								<div class="flex flex-col gap-4">
									{#if hasAdvanced}
										{#if entry.type === 'Fight'}
											<FightForm
												{entry}
												advanced
												running={tasksSession.running}
												onError={reportDraftError}
											/>
											{@render fieldRows(
												advancedFields.filter((row) =>
													[
														'report_to_penguin',
														'penguin_id',
														'report_to_yituliu',
														'yituliu_id'
													].includes(row.field.name)
												),
												entry,
												entryIndex ?? 0,
												tasksSession.running,
												runtimeLocked,
												ruleContext
											)}
										{:else if entry.type === 'Infrast'}
											<InfrastForm
												{entry}
												advanced
												running={tasksSession.running}
												issues={issueByField}
											/>
										{:else}
											{@render fieldRows(
												advancedFields,
												entry,
												entryIndex ?? 0,
												tasksSession.running,
												runtimeLocked,
												ruleContext
											)}
										{/if}
										{@render rawJsonSection(
											entry.type,
											entry.params,
											runtimeLocked || (entry.type === 'Fight' && tasksSession.running)
										)}
									{/if}
								</div>
							</Tabs.Content>
						</Tabs.Root>
					{/key}
				{/if}
			</div>
		{/if}
	</Card.Content>
</Card.Root>
