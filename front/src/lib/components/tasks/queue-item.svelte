<script lang="ts">
	import { Button } from "$lib/components/ui/button/index.js";
	import { Checkbox } from "$lib/components/ui/checkbox/index.js";
	import * as ContextMenu from "$lib/components/ui/context-menu/index.js";
	import ChevronDownIcon from "@lucide/svelte/icons/chevron-down";
	import ChevronUpIcon from "@lucide/svelte/icons/chevron-up";
	import SettingsIcon from "@lucide/svelte/icons/settings";
	import Trash2Icon from "@lucide/svelte/icons/trash-2";
	import { cn } from "$lib/utils.js";
	import { t } from "$lib/i18n/index.svelte.js";
	import type { TaskEntry } from "$lib/api/types.js";

	let {
		entry,
		index,
		total,
		selected,
		locked,
		label,
		onselect,
		onmove,
		onremove,
		onenabledchange,
	}: {
		entry: TaskEntry;
		index: number;
		total: number;
		selected: boolean;
		locked: boolean;
		label: string;
		onselect: () => void;
		onmove: (delta: -1 | 1) => void;
		onremove: () => void;
		onenabledchange: (enabled: boolean) => void;
	} = $props();

	const canMoveUp = $derived(index === 0 || locked);
	const canMoveDown = $derived(index >= total - 1 || locked);
</script>

<ContextMenu.Root>
	<ContextMenu.Trigger>
		<div
			class={cn(
				"group flex items-center gap-1 rounded-md border p-1 transition-colors",
				selected ? "border-primary bg-muted" : "border-transparent hover:bg-muted/50",
			)}
		>
			<Checkbox
				checked={entry.enabled}
				disabled={locked}
				aria-label={t("Web.Tasks.Enabled")}
				onCheckedChange={(checked) => onenabledchange(checked === true)}
				class="ml-1"
			/>

			<button
				type="button"
				class="focus-visible:ring-ring/50 flex min-w-0 flex-1 items-center rounded-sm px-1 py-1 text-left outline-none focus-visible:ring-2"
				aria-pressed={selected}
				onclick={onselect}
			>
				<span
					class={cn(
						"min-w-0 flex-1 truncate text-sm",
						!entry.enabled && "text-muted-foreground",
					)}
				>
					{label}
				</span>
			</button>

			<div
				class={cn(
					"flex shrink-0 items-center gap-0.5 transition-opacity",
					!selected &&
						"opacity-100 [@media(hover:hover)]:opacity-0 [@media(hover:hover)]:group-hover:opacity-100 [@media(hover:hover)]:group-focus-within:opacity-100",
				)}
			>
				<Button
					variant="ghost"
					size="icon-xs"
					disabled={canMoveUp}
					aria-label={t("TaskQueue.MoveUp")}
					title={t("TaskQueue.MoveUp")}
					onclick={() => onmove(-1)}
				>
					<ChevronUpIcon />
				</Button>
				<Button
					variant="ghost"
					size="icon-xs"
					disabled={canMoveDown}
					aria-label={t("TaskQueue.MoveDown")}
					title={t("TaskQueue.MoveDown")}
					onclick={() => onmove(1)}
				>
					<ChevronDownIcon />
				</Button>
				<Button
					variant="ghost"
					size="icon-xs"
					disabled={locked}
					aria-label={t("Common.Delete")}
					title={t("Common.Delete")}
					onclick={onremove}
				>
					<Trash2Icon />
				</Button>
			</div>

			<Button
				variant="ghost"
				size="icon-xs"
				aria-label={t("TaskQueue.TaskSettings")}
				title={t("TaskQueue.TaskSettings")}
				aria-pressed={selected}
				class={cn("shrink-0", selected ? "text-primary" : "text-muted-foreground")}
				onclick={onselect}
			>
				<SettingsIcon />
			</Button>
		</div>
	</ContextMenu.Trigger>

	<ContextMenu.Content>
		<ContextMenu.Item
			disabled={canMoveUp}
			onSelect={() => onmove(-1)}
		>
			<ChevronUpIcon data-icon="inline-start" />
			{t("TaskQueue.MoveUp")}
		</ContextMenu.Item>
		<ContextMenu.Item
			disabled={canMoveDown}
			onSelect={() => onmove(1)}
		>
			<ChevronDownIcon data-icon="inline-start" />
			{t("TaskQueue.MoveDown")}
		</ContextMenu.Item>
		<ContextMenu.Separator />
		<ContextMenu.Item variant="destructive" disabled={locked} onSelect={onremove}>
			<Trash2Icon data-icon="inline-start" />
			{t("Common.Delete")}
		</ContextMenu.Item>
	</ContextMenu.Content>
</ContextMenu.Root>
