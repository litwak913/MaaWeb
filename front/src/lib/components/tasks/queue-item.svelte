<script lang="ts">
	import { Badge } from "$lib/components/ui/badge/index.js";
	import { Button } from "$lib/components/ui/button/index.js";
	import { Switch } from "$lib/components/ui/switch/index.js";
	import ChevronDownIcon from "@lucide/svelte/icons/chevron-down";
	import ChevronUpIcon from "@lucide/svelte/icons/chevron-up";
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
</script>

<div
	class={cn(
		"flex items-center gap-1 rounded-md border p-1 transition-colors",
		selected ? "border-primary bg-muted" : "border-transparent hover:bg-muted/50",
	)}
>
	<button
		type="button"
		class="focus-visible:ring-ring/50 flex min-w-0 flex-1 items-center gap-2 rounded-sm px-1 py-1 text-left outline-none focus-visible:ring-2"
		aria-pressed={selected}
		onclick={onselect}
	>
		<span class="text-muted-foreground w-4 shrink-0 text-right text-xs tabular-nums">
			{index + 1}
		</span>
		<span
			class={cn(
				"min-w-0 flex-1 truncate text-sm",
				!entry.enabled && "text-muted-foreground",
			)}
		>
			{label}
		</span>
		{#if !entry.enabled}
			<Badge variant="outline" class="shrink-0">
				{t("Web.Tasks.Disabled")}
			</Badge>
		{/if}
	</button>

	<div class="flex shrink-0 items-center gap-0.5">
		<Switch
			size="sm"
			checked={entry.enabled}
			disabled={locked}
			aria-label={t("Web.Tasks.Enabled")}
			onCheckedChange={(checked) => onenabledchange(checked)}
		/>
		<Button
			variant="ghost"
			size="icon-xs"
			disabled={locked || index === 0}
			aria-label={t("TaskQueue.MoveUp")}
			title={t("TaskQueue.MoveUp")}
			onclick={() => onmove(-1)}
		>
			<ChevronUpIcon />
		</Button>
		<Button
			variant="ghost"
			size="icon-xs"
			disabled={locked || index >= total - 1}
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
</div>
