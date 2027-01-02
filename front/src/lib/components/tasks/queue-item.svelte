<script lang="ts">
	import { Button } from '$lib/components/ui/button/index.js';
	import { Checkbox } from '$lib/components/ui/checkbox/index.js';
	import * as ContextMenu from '$lib/components/ui/context-menu/index.js';
	import ChevronDownIcon from '@lucide/svelte/icons/chevron-down';
	import ChevronUpIcon from '@lucide/svelte/icons/chevron-up';
	import CopyIcon from '@lucide/svelte/icons/copy';
	import ListStartIcon from '@lucide/svelte/icons/list-start';
	import LoaderCircleIcon from '@lucide/svelte/icons/loader-circle';
	import PlayIcon from '@lucide/svelte/icons/play';
	import PencilIcon from '@lucide/svelte/icons/pencil';
	import SettingsIcon from '@lucide/svelte/icons/settings';
	import Trash2Icon from '@lucide/svelte/icons/trash-2';
	import { cn } from '$lib/utils.js';
	import { t, type MessageKey } from '$lib/i18n/index.svelte.js';
	import type { EntryRunStatus, TaskEntry } from '$lib/api/types.js';

	const STATUS_KEYS: Record<Exclude<EntryRunStatus, 'idle'>, MessageKey> = {
		pending: 'Web.Tasks.EntryStatus.Pending',
		running: 'Web.Tasks.EntryStatus.Running',
		completed: 'Web.Tasks.EntryStatus.Completed',
		error: 'Web.Tasks.EntryStatus.Error',
		stopped: 'Web.Tasks.EntryStatus.Stopped',
		skipped: 'Web.Tasks.EntryStatus.Skipped'
	};

	const STATUS_STYLES: Record<EntryRunStatus, string> = {
		idle: '',
		pending: 'border-border bg-muted/40',
		running: 'border-blue-500/50 bg-blue-500/10',
		completed: 'border-emerald-500/40 bg-emerald-500/10',
		error: 'border-red-500/40 bg-red-500/10',
		stopped: 'border-amber-500/40 bg-amber-500/10',
		skipped: 'border-transparent bg-muted/30 opacity-60'
	};

	const STATUS_BADGES: Record<Exclude<EntryRunStatus, 'idle'>, string> = {
		pending: 'bg-muted text-muted-foreground',
		running: 'bg-blue-500/20 text-blue-700 dark:text-blue-300',
		completed: 'bg-emerald-500/20 text-emerald-700 dark:text-emerald-300',
		error: 'bg-red-500/20 text-red-700 dark:text-red-300',
		stopped: 'bg-amber-500/20 text-amber-700 dark:text-amber-300',
		skipped: 'bg-muted text-muted-foreground'
	};

	let {
		entry,
		index,
		total,
		selected,
		locked,
		canRun,
		canCopy,
		unsupported = false,
		label,
		status,
		isCurrent,
		onselect,
		onmove,
		onrunonce,
		onrunfromhere,
		onrename,
		oncopy,
		onremove,
		onenabledchange
	}: {
		entry: TaskEntry;
		index: number;
		total: number;
		selected: boolean;
		locked: boolean;
		canRun: boolean;
		canCopy: boolean;
		/** 未在 daemon 注册的类型：仅展示与移除，不参与执行 */
		unsupported?: boolean;
		label: string;
		status: EntryRunStatus;
		isCurrent: boolean;
		onselect: () => void;
		onmove: (delta: -1 | 1) => void;
		onrunonce: () => void;
		onrunfromhere: () => void;
		onrename: () => void;
		oncopy: () => void;
		onremove: () => void;
		onenabledchange: (enabled: boolean) => void;
	} = $props();

	const canMoveUp = $derived(index === 0 || locked);
	const canMoveDown = $derived(index >= total - 1 || locked);
	const statusLabel = $derived(status === 'idle' ? null : t(STATUS_KEYS[status]));
</script>

<ContextMenu.Root>
	<ContextMenu.Trigger>
		<div
			data-status={status}
			data-current={isCurrent ? 'true' : undefined}
			class={cn(
				'group flex items-center gap-1 rounded-md border p-1 transition-colors',
				status === 'idle' || status === 'skipped'
					? selected
						? 'border-primary/60 bg-muted'
						: 'border-transparent hover:bg-muted/50'
					: STATUS_STYLES[status]
			)}
		>
			<Checkbox
				checked={entry.enabled}
				disabled={locked}
				aria-label={t('Web.Tasks.Enabled')}
				onCheckedChange={(checked) => onenabledchange(checked === true)}
				class="ml-1"
			/>

			<button
				type="button"
				class="flex min-w-0 flex-1 items-center gap-1.5 rounded-sm px-1 py-1 text-left outline-none focus-visible:ring-2 focus-visible:ring-ring/50"
				aria-pressed={selected}
				onclick={onselect}
			>
				{#if isCurrent}
					<LoaderCircleIcon
						class="size-3.5 shrink-0 animate-spin text-blue-600 dark:text-blue-400"
						aria-hidden="true"
					/>
				{/if}
				<span
					class={cn('min-w-0 flex-1 truncate text-sm', !entry.enabled && 'text-muted-foreground')}
				>
					{label}
				</span>
				{#if !entry.enabled}
					<span
						class="shrink-0 rounded border border-dashed px-1 text-[10px] leading-4 text-muted-foreground"
					>
						{t('Web.Tasks.Disabled')}
					</span>
				{/if}
				{#if unsupported}
					<span
						title={t('Web.Tasks.UnsupportedEntryTitle')}
						class="shrink-0 rounded border border-dashed border-amber-500/60 px-1 text-[10px] leading-4 text-amber-700 dark:text-amber-300"
					>
						{t('Web.Tasks.UnsupportedBadge')}
					</span>
				{/if}
				{#if status !== 'idle' && statusLabel}
					<span
						title={statusLabel}
						class={cn(
							'shrink-0 rounded px-1 text-[10px] leading-4 font-medium',
							STATUS_BADGES[status]
						)}
					>
						{statusLabel}
					</span>
				{/if}
			</button>

			<!-- 对齐 WPF：行内只放复制/重命名/删除，上移下移交给右键菜单与拖拽 -->
			<div
				class={cn(
					'flex shrink-0 items-center gap-0.5 transition-opacity',
					!selected &&
						'opacity-100 [@media(hover:hover)]:opacity-0 [@media(hover:hover)]:group-focus-within:opacity-100 [@media(hover:hover)]:group-hover:opacity-100'
				)}
			>
				<Button
					variant="ghost"
					size="icon-xs"
					disabled={!canCopy}
					aria-label={t('Common.Copy')}
					title={t('Common.Copy')}
					onclick={oncopy}
				>
					<CopyIcon />
				</Button>
				<Button
					variant="ghost"
					size="icon-xs"
					disabled={locked}
					aria-label={t('TaskQueue.Rename')}
					title={t('TaskQueue.Rename')}
					onclick={onrename}
				>
					<PencilIcon />
				</Button>
				<Button
					variant="ghost"
					size="icon-xs"
					disabled={locked}
					aria-label={t('Common.Delete')}
					title={t('Common.Delete')}
					onclick={onremove}
				>
					<Trash2Icon />
				</Button>
			</div>

			<Button
				variant="ghost"
				size="icon-xs"
				aria-label={t('TaskQueue.TaskSettings')}
				title={t('TaskQueue.TaskSettings')}
				aria-pressed={selected}
				class={cn('shrink-0', selected ? 'text-primary' : 'text-muted-foreground')}
				onclick={onselect}
			>
				<SettingsIcon />
			</Button>
		</div>
	</ContextMenu.Trigger>

	<ContextMenu.Content>
		<ContextMenu.Item disabled={!canRun} onSelect={onrunonce}>
			<PlayIcon data-icon="inline-start" />
			{t('TaskQueue.RunOnce')}
		</ContextMenu.Item>
		<ContextMenu.Item disabled={!canRun} onSelect={onrunfromhere}>
			<ListStartIcon data-icon="inline-start" />
			{t('TaskQueue.RunFromHere')}
		</ContextMenu.Item>
		<ContextMenu.Separator />
		<ContextMenu.Item disabled={canMoveUp} onSelect={() => onmove(-1)}>
			<ChevronUpIcon data-icon="inline-start" />
			{t('TaskQueue.MoveUp')}
		</ContextMenu.Item>
		<ContextMenu.Item disabled={canMoveDown} onSelect={() => onmove(1)}>
			<ChevronDownIcon data-icon="inline-start" />
			{t('TaskQueue.MoveDown')}
		</ContextMenu.Item>
		<ContextMenu.Separator />
		<ContextMenu.Item disabled={!canCopy} onSelect={oncopy}>
			<CopyIcon data-icon="inline-start" />
			{t('Common.Copy')}
		</ContextMenu.Item>
		<ContextMenu.Item disabled={locked} onSelect={onrename}>
			<PencilIcon data-icon="inline-start" />
			{t('TaskQueue.Rename')}
		</ContextMenu.Item>
		<ContextMenu.Separator />
		<ContextMenu.Item variant="destructive" disabled={locked} onSelect={onremove}>
			<Trash2Icon data-icon="inline-start" />
			{t('Common.Delete')}
		</ContextMenu.Item>
	</ContextMenu.Content>
</ContextMenu.Root>
