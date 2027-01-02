<script lang="ts">
	import { navigate } from 'sv-router/generated';
	import * as Alert from '$lib/components/ui/alert/index.js';
	import * as AlertDialog from '$lib/components/ui/alert-dialog/index.js';
	import { Badge } from '$lib/components/ui/badge/index.js';
	import { Button, buttonVariants } from '$lib/components/ui/button/index.js';
	import * as Card from '$lib/components/ui/card/index.js';
	import * as DropdownMenu from '$lib/components/ui/dropdown-menu/index.js';
	import * as Empty from '$lib/components/ui/empty/index.js';
	import { Spinner } from '$lib/components/ui/spinner/index.js';
	import PlusIcon from '@lucide/svelte/icons/plus';
	import TriangleAlertIcon from '@lucide/svelte/icons/triangle-alert';
	import XIcon from '@lucide/svelte/icons/x';
	import { getStatus } from '$lib/api/status.svelte.js';
	import { ADDABLE_TASK_TYPES, tasksSession } from '$lib/api/tasks.svelte.js';
	import { taskEntryDisplayName, taskTypeLabel } from '$lib/tasks/task-entry.js';
	import { cn } from '$lib/utils.js';
	import { t, type MessageKey } from '$lib/i18n/index.svelte.js';
	import type { TaskEntry, TaskTypeDescriptor } from '$lib/api/types.js';
	import QueueItem from './queue-item.svelte';
	import RenameTaskDialog from './rename-task-dialog.svelte';

	const snapshot = $derived(getStatus());
	const running = $derived(tasksSession.running);
	const linking = $derived(tasksSession.linking);
	const stopping = $derived(tasksSession.stopping);
	const starting = $derived(tasksSession.starting);
	const saving = $derived(tasksSession.saving);
	const dirty = $derived(tasksSession.dirty);
	const locked = $derived(running || linking);
	const canRun = $derived(!running && !linking && !starting && !stopping);
	const hasStartUp = $derived(tasksSession.hasStartUp);

	let renameOpen = $state(false);
	let renameIndex = $state<number | null>(null);
	const renameEntry = $derived(
		renameIndex !== null ? (tasksSession.queue[renameIndex] ?? null) : null
	);
	const renameTypeLabel = $derived(
		renameEntry ? taskTypeLabel(renameEntry.type, tasksSession.descriptorFor(renameEntry.type)) : ''
	);

	let removeOpen = $state(false);
	let removeTarget = $state<{ index: number; positionLabel: string; name: string } | null>(null);
	const removeMessage = $derived(
		removeTarget
			? t('TaskQueue.ConfirmDeleteTaskMessage', [removeTarget.positionLabel, removeTarget.name])
			: ''
	);

	let dragIndex = $state<number | null>(null);
	let dropIndex = $state<number | null>(null);

	const statusKind = $derived<'idle' | 'connected' | 'running' | 'connecting'>(
		running
			? 'running'
			: linking || snapshot?.starting
				? 'connecting'
				: snapshot?.connected
					? 'connected'
					: 'idle'
	);
	const statusKey = $derived<MessageKey>(
		statusKind === 'running'
			? 'Web.Tasks.Status.Running'
			: statusKind === 'connecting'
				? 'Web.Tasks.Status.Connecting'
				: statusKind === 'connected'
					? 'Web.Tasks.Status.Connected'
					: 'Web.Tasks.Status.Idle'
	);
	const currentChain = $derived(tasksSession.currentChain ?? snapshot?.current_chain ?? null);

	const addableTypes = $derived.by(() =>
		ADDABLE_TASK_TYPES.map((type) => tasksSession.descriptorFor(type)).filter(
			(descriptor): descriptor is TaskTypeDescriptor => descriptor !== undefined
		)
	);

	/** 未登记类型的条目：只展示与移除，不参与执行（后端同样拒绝启动）。 */
	const unsupportedIndices = $derived(tasksSession.unsupportedIndices);
	const unsupportedTypesLabel = $derived.by(() => {
		const types: string[] = [];
		for (const index of unsupportedIndices) {
			const type = tasksSession.queue[index]?.type ?? '';
			if (type.length > 0 && !types.includes(type)) {
				types.push(type);
			}
		}
		return types.join(', ');
	});

	function labelFor(entry: TaskEntry, descriptor: TaskTypeDescriptor | undefined): string {
		return taskEntryDisplayName(entry, descriptor);
	}

	function openRename(index: number): void {
		if (locked || !tasksSession.queue[index]) {
			return;
		}
		renameIndex = index;
		renameOpen = true;
	}

	function confirmRename(name: string): void {
		if (renameIndex === null) {
			return;
		}
		tasksSession.renameTask(renameIndex, name);
	}

	function openRemove(index: number): void {
		const entry = tasksSession.queue[index];
		if (locked || !entry) {
			return;
		}
		const descriptor = tasksSession.descriptorFor(entry.type);
		removeTarget = {
			index,
			positionLabel: `${index + 1}-${taskTypeLabel(entry.type, descriptor)}`,
			name: labelFor(entry, descriptor)
		};
		removeOpen = true;
	}

	function confirmRemove(): void {
		const target = removeTarget;
		removeOpen = false;
		// 对齐 WPF：确认后再次检查空闲状态，运行中不删除
		if (!target || locked) {
			return;
		}
		tasksSession.removeTask(target.index);
	}

	function goToConnection(): void {
		tasksSession.dismissConnectionRequired();
		void navigate('/settings/connection');
	}

	function resetDrag(): void {
		dragIndex = null;
		dropIndex = null;
	}

	function handleDragStart(event: DragEvent, index: number): void {
		if (locked) {
			event.preventDefault();
			return;
		}
		dragIndex = index;
		dropIndex = null;
		if (event.dataTransfer) {
			event.dataTransfer.effectAllowed = 'move';
			event.dataTransfer.setData('text/plain', String(index));
		}
	}

	function handleDragOver(event: DragEvent, index: number): void {
		if (locked || dragIndex === null) {
			return;
		}
		event.preventDefault();
		if (!(event.currentTarget instanceof HTMLElement)) {
			return;
		}
		const rect = event.currentTarget.getBoundingClientRect();
		dropIndex = event.clientY < rect.top + rect.height / 2 ? index : index + 1;
		if (event.dataTransfer) {
			event.dataTransfer.dropEffect = 'move';
		}
	}

	function handleListDragOver(event: DragEvent): void {
		if (!locked && dragIndex !== null) {
			event.preventDefault();
		}
	}

	function handleDrop(event: DragEvent): void {
		event.preventDefault();
		const from = dragIndex;
		const insertion = dropIndex;
		resetDrag();
		if (locked || from === null || insertion === null) {
			return;
		}
		const target = insertion > from ? insertion - 1 : insertion;
		if (target !== from) {
			tasksSession.reorderTask(from, target);
		}
	}
</script>

<Card.Root class="flex h-full min-h-0 flex-col">
	<Card.Header>
		<Card.Title>{t('Web.Tasks.QueueTitle')}</Card.Title>
		<Card.Action>
			{#if dirty}
				<Badge variant="outline">{t('Web.Tasks.Unsaved')}</Badge>
			{/if}
		</Card.Action>
	</Card.Header>

	<Card.Content class="flex min-h-0 flex-1 flex-col gap-2 overflow-hidden px-2 pb-2">
		{#if tasksSession.structureConflict}
			<Alert.Root variant="destructive">
				<TriangleAlertIcon />
				<Alert.Title>{t('Web.Tasks.StructureLockedTitle')}</Alert.Title>
				<Alert.Description>{t('Web.Tasks.StructureLockedDescription')}</Alert.Description>
				<Alert.Action>
					<Button
						variant="ghost"
						size="icon-xs"
						aria-label={t('Web.Tasks.Dismiss')}
						title={t('Web.Tasks.Dismiss')}
						onclick={() => tasksSession.dismissStructureConflict()}
					>
						<XIcon />
					</Button>
				</Alert.Action>
			</Alert.Root>
		{/if}

		{#if locked}
			<p class="text-xs text-muted-foreground">{t('Web.Tasks.QueueLockedHint')}</p>
		{/if}

		{#if unsupportedIndices.length > 0}
			<Alert.Root>
				<TriangleAlertIcon />
				<Alert.Title>
					{t('Web.Tasks.UnsupportedAlertTitle', { count: unsupportedIndices.length })}
				</Alert.Title>
				<Alert.Description>
					{t('Web.Tasks.UnsupportedAlertDescription', { types: unsupportedTypesLabel })}
				</Alert.Description>
				<Alert.Action>
					<Button
						variant="outline"
						size="sm"
						disabled={locked}
						onclick={() => tasksSession.removeUnsupported()}
					>
						{t('Web.Tasks.UnsupportedRemoveAll')}
					</Button>
				</Alert.Action>
			</Alert.Root>
		{/if}

		<div class="min-h-0 flex-1 overflow-y-auto">
			{#if !tasksSession.loaded}
				<p class="p-2 text-sm text-muted-foreground">{t('Web.Tasks.Loading')}</p>
			{:else if tasksSession.queue.length === 0}
				<Empty.Root class="p-4">
					<Empty.Header>
						<Empty.Title>{t('Web.Tasks.QueueEmpty')}</Empty.Title>
						<Empty.Description>{t('Web.Tasks.QueueEmptyHint')}</Empty.Description>
					</Empty.Header>
				</Empty.Root>
			{:else}
				<ul
					class="flex flex-col gap-1"
					title={locked ? undefined : t('Common.LabelSequence.Tip')}
					ondragover={handleListDragOver}
					ondrop={handleDrop}
				>
					{#each tasksSession.queue as entry, index (index)}
						<li
							class={cn('relative', dragIndex === index && 'opacity-50')}
							draggable={!locked}
							ondragstart={(event) => handleDragStart(event, index)}
							ondragover={(event) => handleDragOver(event, index)}
							ondragend={resetDrag}
						>
							{#if dragIndex !== null && dropIndex === index}
								<span
									class="pointer-events-none absolute inset-x-1 -top-1 z-10 h-0.5 rounded-full bg-primary"
									aria-hidden="true"
								></span>
							{/if}
							<QueueItem
								{entry}
								{index}
								total={tasksSession.queue.length}
								selected={tasksSession.selectedIndex === index}
								{locked}
								canRun={canRun && !tasksSession.isUnsupportedType(entry.type)}
								canCopy={!locked && entry.type !== 'StartUp' && !unsupportedIndices.includes(index)}
								unsupported={unsupportedIndices.includes(index)}
								status={tasksSession.entryStatus(index)}
								isCurrent={tasksSession.currentEntryIndex === index}
								label={labelFor(entry, tasksSession.descriptorFor(entry.type))}
								onselect={() => tasksSession.select(index)}
								onmove={(delta: -1 | 1) => tasksSession.moveTask(index, delta)}
								onrunonce={() => void tasksSession.runOnce(index)}
								onrunfromhere={() => void tasksSession.runFromHere(index)}
								onrename={() => openRename(index)}
								oncopy={() => tasksSession.copyTask(index)}
								onremove={() => openRemove(index)}
								onenabledchange={(enabled: boolean) => tasksSession.setEnabled(index, enabled)}
							/>
							{#if dragIndex !== null && dropIndex === tasksSession.queue.length && index === tasksSession.queue.length - 1}
								<span
									class="pointer-events-none absolute inset-x-1 -bottom-1 z-10 h-0.5 rounded-full bg-primary"
									aria-hidden="true"
								></span>
							{/if}
						</li>
					{/each}
				</ul>
			{/if}
		</div>
	</Card.Content>

	<Card.Footer class="flex-col items-stretch gap-2">
		<!-- 对齐 WPF：新建 / 全选 / 反选 并排为队列列表下方的工具条 -->
		<div class="grid grid-cols-[auto_minmax(0,1fr)_minmax(0,1fr)] items-stretch">
			<DropdownMenu.Root>
				<DropdownMenu.Trigger
					class={cn(buttonVariants({ variant: 'outline', size: 'icon' }), 'rounded-r-none')}
					disabled={locked || !tasksSession.loaded || !tasksSession.descriptorsLoaded}
					aria-label={t('TaskQueue.AddTask')}
					title={t('TaskQueue.AddTask')}
				>
					<PlusIcon />
				</DropdownMenu.Trigger>
				<DropdownMenu.Content class="max-h-80">
					<DropdownMenu.Group>
						{#each addableTypes as descriptor (descriptor.type)}
							<DropdownMenu.Item
								disabled={descriptor.type === 'StartUp' && hasStartUp}
								onSelect={() => tasksSession.addTask(descriptor.type)}
							>
								<span class="min-w-0 flex-1 truncate">
									{t(descriptor.label_key as MessageKey)}
								</span>
								{#if descriptor.fields.length === 0}
									<Badge variant="outline">{t('Web.Tasks.JsonAdvanced')}</Badge>
								{/if}
							</DropdownMenu.Item>
						{/each}
					</DropdownMenu.Group>
				</DropdownMenu.Content>
			</DropdownMenu.Root>
			<Button
				variant="outline"
				class="-ml-px w-full rounded-none"
				disabled={locked || !tasksSession.loaded || tasksSession.queue.length === 0}
				onclick={() => tasksSession.selectAllEnabled()}
			>
				{t('TaskQueue.SelectAll')}
			</Button>
			<Button
				variant="outline"
				class="-ml-px w-full rounded-l-none"
				disabled={locked || !tasksSession.loaded || tasksSession.queue.length === 0}
				onclick={() => tasksSession.invertEnabled()}
			>
				{t('TaskQueue.InverseClear.Inverse')}
			</Button>
		</div>

		<div class="flex flex-wrap items-center gap-x-2 gap-y-1 text-xs">
			<Badge variant={statusKind === 'running' ? 'default' : 'secondary'}>
				{t(statusKey)}
			</Badge>
			{#if running && currentChain}
				<span class="min-w-0 truncate text-muted-foreground">
					{t('Web.Tasks.CurrentChain', { chain: currentChain })}
				</span>
			{/if}
		</div>

		{#if tasksSession.connectionRequired}
			<Alert.Root>
				<TriangleAlertIcon />
				<Alert.Title>{t('Web.Tasks.ConnectionRequiredTitle')}</Alert.Title>
				<Alert.Description>{t('Web.Tasks.ConnectionRequiredDescription')}</Alert.Description>
				<Alert.Action>
					<Button variant="outline" size="sm" onclick={goToConnection}>
						{t('Web.Tasks.GoToConnection')}
					</Button>
				</Alert.Action>
			</Alert.Root>
		{/if}

		<Button
			variant="secondary"
			class="w-full"
			disabled={!dirty || saving || linking}
			onclick={() => void tasksSession.save()}
		>
			{#if saving}
				<Spinner data-icon="inline-start" />
				{t('Web.Tasks.Saving')}
			{:else}
				{t('Web.Tasks.Save')}
			{/if}
		</Button>

		{#if running || linking}
			<Button
				variant="destructive"
				size="lg"
				class="w-full"
				disabled={stopping}
				onclick={() => void tasksSession.stop()}
			>
				{#if stopping}
					<Spinner data-icon="inline-start" />
					{t('Web.Tasks.Stopping')}
				{:else if linking}
					{t('Web.Tasks.CancelConnecting')}
				{:else}
					{t('Common.Stop')}
				{/if}
			</Button>
		{:else}
			<Button
				size="lg"
				class="w-full"
				disabled={starting || !tasksSession.loaded}
				onclick={() => void tasksSession.start()}
			>
				{#if starting}
					<Spinner data-icon="inline-start" />
					{t('Web.Tasks.Starting')}
				{:else}
					{t('TaskQueue.LinkStart')}
				{/if}
			</Button>
		{/if}
	</Card.Footer>
</Card.Root>

<RenameTaskDialog
	bind:open={renameOpen}
	entry={renameEntry}
	typeLabel={renameTypeLabel}
	{locked}
	onconfirm={confirmRename}
/>

<AlertDialog.Root bind:open={removeOpen}>
	<AlertDialog.Content>
		<AlertDialog.Header>
			<AlertDialog.Title>{t('TaskQueue.ConfirmDeleteTask')}</AlertDialog.Title>
			<AlertDialog.Description>{removeMessage}</AlertDialog.Description>
		</AlertDialog.Header>
		<AlertDialog.Footer>
			<AlertDialog.Cancel variant="outline">{t('Common.No')}</AlertDialog.Cancel>
			<AlertDialog.Action variant="destructive" disabled={locked} onclick={confirmRemove}>
				{t('Common.Yes')}
			</AlertDialog.Action>
		</AlertDialog.Footer>
	</AlertDialog.Content>
</AlertDialog.Root>
