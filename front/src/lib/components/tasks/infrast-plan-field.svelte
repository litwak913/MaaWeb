<script lang="ts">
	import { onMount } from 'svelte';
	import * as Alert from '$lib/components/ui/alert/index.js';
	import { Button } from '$lib/components/ui/button/index.js';
	import * as Field from '$lib/components/ui/field/index.js';
	import * as Select from '$lib/components/ui/select/index.js';
	import { Spinner } from '$lib/components/ui/spinner/index.js';
	import { infrastPlans } from '$lib/api/infrast-plans.svelte.js';
	import type { InfrastPlanSummary, TaskEntry } from '$lib/api/types.js';
	import { getLocale, t, type MessageKey } from '$lib/i18n/index.svelte.js';
	import {
		hasMixedPeriod,
		hasPeriod,
		matchingPlanIndex,
		planAuto,
		planDisplayName,
		planId,
		selectPlan,
		selectPlanFile
	} from '$lib/tasks/infrast-params.js';
	import InfrastImportDialog from './infrast-import-dialog.svelte';
	import ParamHelp from './param-help.svelte';

	/** 计划下拉里「按时间段自动」的哨兵值（daemon 只接受具体下标）。 */
	const AUTO = '__auto__';

	let {
		entry,
		disabled,
		invalid,
		inputId,
		errorKey,
		planErrorKey
	}: {
		entry: TaskEntry;
		disabled: boolean;
		invalid: boolean;
		inputId: string;
		errorKey: MessageKey | null;
		planErrorKey?: MessageKey | null;
	} = $props();

	let importOpen = $state(false);

	onMount(() => {
		void infrastPlans.load();
	});

	const catalog = $derived(infrastPlans.catalog);
	const plans = $derived(catalog?.plans ?? []);
	const currentId = $derived(planId(entry));
	const summary = $derived(plans.find((plan) => plan.id === currentId));
	const unknown = $derived(currentId !== '' && catalog !== null && summary === undefined);
	const autoAvailable = $derived(summary ? hasPeriod(summary) : false);
	const auto = $derived(autoAvailable && planAuto(entry));
	const storedIndex = $derived(
		typeof entry.params.plan_index === 'number' && Number.isInteger(entry.params.plan_index)
			? entry.params.plan_index
			: 0
	);
	const indexOutOfRange = $derived(
		summary !== undefined && (storedIndex < 0 || storedIndex >= summary.plan_count)
	);
	const matchedIndex = $derived(summary ? matchingPlanIndex(summary, new Date()) : null);
	const effectiveIndex = $derived(
		auto ? (matchedIndex ?? summary?.plans[0]?.index ?? 0) : storedIndex
	);
	const selectedPlan = $derived(summary?.plans.find((plan) => plan.index === effectiveIndex));
	const generatorUrl = $derived(
		`https://docs.maa.plus/${getLocale()}/protocol/base-scheduling-schema.html`
	);

	function planLabel(plan: InfrastPlanSummary): string {
		return plan.label_key ? t(plan.label_key as MessageKey) : plan.name;
	}

	const fileItems = $derived.by(() => {
		const items = plans.map((plan) => ({ value: plan.id, label: planLabel(plan) }));
		if (unknown) items.push({ value: currentId, label: currentId });
		return items;
	});
	const builtinItems = $derived(fileItems.filter((item) => item.value.startsWith('builtin/')));
	const importedItems = $derived(fileItems.filter((item) => item.value.startsWith('imported/')));

	const planItems = $derived.by(() => {
		if (!summary) return [];
		const items: { value: string; label: string }[] = [];
		if (autoAvailable) {
			const matched = summary.plans.find((plan) => plan.index === matchedIndex) ?? summary.plans[0];
			items.push({
				value: AUTO,
				label: t('Infrast.Custom.TimeSchedule', [matched ? planDisplayName(matched) : '???'])
			});
		}
		for (const plan of summary.plans) {
			items.push({ value: String(plan.index), label: planDisplayName(plan) });
		}
		if (!auto && indexOutOfRange) {
			items.push({
				value: String(storedIndex),
				label: t('Web.Infrast.PlanOutOfRange', { index: storedIndex })
			});
		}
		return items;
	});
	const planValue = $derived(auto ? AUTO : String(storedIndex));

	function handleFile(next: string): void {
		if (disabled || !next || next === currentId) return;
		selectPlanFile(entry, next, infrastPlans.plan(next), new Date());
	}

	function handlePlan(next: string): void {
		if (disabled || !summary) return;
		selectPlan(entry, next === AUTO ? 'auto' : Number(next), summary, new Date());
	}

	function handleImported(imported: InfrastPlanSummary): void {
		selectPlanFile(entry, imported.id, infrastPlans.plan(imported.id) ?? imported, new Date());
	}
</script>

<Field.FieldGroup class="gap-3">
	<Field.Field data-invalid={invalid || unknown} data-disabled={disabled}>
		<div class="flex items-center gap-1.5">
			<Field.FieldLabel for={`${inputId}-file`}>{t('Infrast.Custom.File')}</Field.FieldLabel>
			{#if infrastPlans.loading}
				<Spinner aria-label={t('Web.Tasks.Loading')} />
			{/if}
		</div>
		<div class="flex items-center gap-2">
			<Select.Root
				type="single"
				value={currentId || undefined}
				items={fileItems}
				onValueChange={handleFile}
			>
				<Select.Trigger
					id={`${inputId}-file`}
					class="min-w-0 flex-1"
					{disabled}
					aria-invalid={invalid || unknown}
				>
					<Select.Value placeholder={t('Web.Task.Field.SelectPlaceholder')} />
				</Select.Trigger>
				<Select.Content>
					{#if builtinItems.length}
						<Select.Group>
							<Select.GroupHeading>{t('Infrast.DefaultInfrast')}</Select.GroupHeading>
							{#each builtinItems as item (item.value)}
								<Select.Item value={item.value} label={item.label} />
							{/each}
						</Select.Group>
					{/if}
					{#if importedItems.length}
						<Select.Group>
							<Select.GroupHeading>{t('Web.Infrast.Imported')}</Select.GroupHeading>
							{#each importedItems as item (item.value)}
								<Select.Item value={item.value} label={item.label} />
							{/each}
						</Select.Group>
					{/if}
					{#if unknown}
						<Select.Group>
							<Select.GroupHeading>{t('Web.Infrast.UnknownPlan')}</Select.GroupHeading>
							<Select.Item value={currentId} label={currentId} />
						</Select.Group>
					{/if}
				</Select.Content>
			</Select.Root>
			<Button variant="outline" size="sm" {disabled} onclick={() => (importOpen = true)}>
				{t('Web.Infrast.Import')}
			</Button>
		</div>
		{#if unknown}
			<Field.FieldError>{t('Web.Error.TaskReason.InfrastPlanNotFound')}</Field.FieldError>
		{:else if errorKey}
			<Field.FieldError>{t(errorKey)}</Field.FieldError>
		{/if}
	</Field.Field>

	<Field.Field data-invalid={invalid || indexOutOfRange} data-disabled={disabled || !summary}>
		<div class="flex items-center gap-1.5">
			<Field.FieldLabel for={`${inputId}-plan`}>{t('Infrast.Custom.Plan')}</Field.FieldLabel>
			<ParamHelp text={t('Infrast.Custom.Plan.Tip')} />
		</div>
		<Select.Root type="single" value={planValue} items={planItems} onValueChange={handlePlan}>
			<Select.Trigger
				id={`${inputId}-plan`}
				class="w-full"
				disabled={disabled || !summary}
				aria-invalid={invalid || indexOutOfRange}
			>
				<Select.Value placeholder={t('Web.Task.Field.SelectPlaceholder')} />
			</Select.Trigger>
			<Select.Content>
				<Select.Group>
					{#each planItems as item (item.value)}
						<Select.Item value={item.value} label={item.label} />
					{/each}
				</Select.Group>
			</Select.Content>
		</Select.Root>
		{#if selectedPlan}
			{#if selectedPlan.period.length}
				<Field.FieldDescription>
					{selectedPlan.period.map(([start, end]) => `${start} - ${end}`).join(' / ')}
				</Field.FieldDescription>
			{/if}
			{#if selectedPlan.description}
				<Field.FieldDescription>{selectedPlan.description}</Field.FieldDescription>
			{/if}
			{#if selectedPlan.description_post}
				<Field.FieldDescription>{selectedPlan.description_post}</Field.FieldDescription>
			{/if}
		{/if}
		{#if auto && matchedIndex === null}
			<Field.FieldDescription>{t('Web.Infrast.PlanFallback')}</Field.FieldDescription>
		{/if}
		{#if summary && hasMixedPeriod(summary)}
			<Field.FieldDescription>{t('Infrast.Custom.FileHasPlanNoPeriod')}</Field.FieldDescription>
		{/if}
		{#if planErrorKey}
			<Field.FieldError>{t(planErrorKey)}</Field.FieldError>
		{:else if indexOutOfRange}
			<Field.FieldError>{t('Web.Error.TaskReason.InfrastPlanIndexOutOfRange')}</Field.FieldError>
		{/if}
	</Field.Field>

	<Field.FieldDescription>
		<a href={generatorUrl} target="_blank" rel="noreferrer">
			{t('Infrast.CustomInfrastGenerator')}
		</a>
	</Field.FieldDescription>

	{#if infrastPlans.failed}
		<Alert.Root>
			<Alert.Description>
				{t('Web.Infrast.CatalogUnavailable')}
				<Button size="sm" variant="outline" onclick={() => infrastPlans.load()}>
					{t('Web.Infrast.Retry')}
				</Button>
			</Alert.Description>
		</Alert.Root>
	{/if}

	<InfrastImportDialog bind:open={importOpen} onimported={handleImported} />
</Field.FieldGroup>
