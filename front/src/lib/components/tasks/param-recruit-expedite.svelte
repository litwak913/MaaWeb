<script lang="ts">
	import { Checkbox } from '$lib/components/ui/checkbox/index.js';
	import * as Field from '$lib/components/ui/field/index.js';
	import { tasksSession } from '$lib/api/tasks.svelte.js';
	import type { TaskEntry } from '$lib/api/types.js';
	import { t } from '$lib/i18n/index.svelte.js';
	import ParamHelp from './param-help.svelte';

	let { entry, running }: { entry: TaskEntry; running: boolean } = $props();

	// 本轮已注入加急许可（追加前由 daemon 注入，运行中改参不会撤销）。
	const active = $derived(
		running &&
			tasksSession.activeTasks.some(
				(task) => task.index === tasksSession.selectedIndex && task.expedite_once
			)
	);
	const once = $derived(active || tasksSession.expediteOnce.has(entry));
	const inputId = $derived(
		`task-field-${tasksSession.selectedIndex ?? 0}-Recruit-expedite`
	);

	function toggle(checked: boolean): void {
		if (running) return;
		if (checked) tasksSession.expediteOnce.add(entry);
		else tasksSession.expediteOnce.delete(entry);
	}
</script>

<Field.Field>
	<div class="flex min-w-0 items-center gap-2">
		<Checkbox
			id={inputId}
			checked={once}
			disabled={running}
			onCheckedChange={(checked) => toggle(checked === true)}
		/>
		<Field.FieldLabel for={inputId}>{t('Recruit.AutoUseExpedited')}</Field.FieldLabel>
		<ParamHelp text={t('Recruit.AutoUseExpedited.Tip')} />
	</div>
	{#if once}
		<Field.FieldDescription>
			{t(active ? 'Web.Recruit.ExpediteOnceActive' : 'Web.Recruit.ExpediteOnce')}
		</Field.FieldDescription>
	{/if}
</Field.Field>
