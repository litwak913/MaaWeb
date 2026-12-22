<script lang="ts">
	import { Badge } from "$lib/components/ui/badge/index.js";
	import CircleCheckIcon from "@lucide/svelte/icons/circle-check";
	import TriangleAlertIcon from "@lucide/svelte/icons/triangle-alert";
	import { formatClock, t, tm } from "$lib/i18n/index.svelte.js";
	import { cn } from "$lib/utils.js";
	import type { LogEntry } from "$lib/api/run-log.svelte.js";
	import { formatDuration } from "$lib/tasks/log-format.js";

	let { entry }: { entry: LogEntry } = $props();

	const chains = $derived(entry.chains ?? []);
	const finishedTasks = $derived(entry.finished_tasks ?? []);
	const hasErrors = $derived(
		entry.level === "error" ||
			entry.level === "warning" ||
			chains.some((chain) => chain.status === "error"),
	);

	const STATUS_KEYS = {
		completed: "Web.Log.ChainStatus.completed",
		error: "Web.Log.ChainStatus.error",
		stopped: "Web.Log.ChainStatus.stopped",
		running: "Web.Log.ChainStatus.running",
		pending: "Web.Log.ChainStatus.pending",
	} as const;

	function statusLabel(status: string): string {
		const key = STATUS_KEYS[status as keyof typeof STATUS_KEYS];
		return key ? t(key) : status;
	}
</script>

<div
	class={cn(
		"rounded-md px-3 py-2.5 text-sm ring-1",
		hasErrors ? "bg-amber-500/5 ring-amber-500/50" : "bg-emerald-500/5 ring-emerald-500/50",
	)}
>
	<div class="flex items-center gap-2">
		{#if hasErrors}
			<TriangleAlertIcon class="size-4 shrink-0 text-amber-600 dark:text-amber-400" />
		{:else}
			<CircleCheckIcon class="size-4 shrink-0 text-emerald-600 dark:text-emerald-400" />
		{/if}
		<span
			class={cn(
				"font-semibold",
				hasErrors
					? "text-amber-700 dark:text-amber-300"
					: "text-emerald-700 dark:text-emerald-300",
			)}
		>
			{tm(entry.message)}
		</span>
		<span class="text-muted-foreground ml-auto shrink-0 font-mono text-xs tabular-nums">
			{formatClock(entry.at)}
		</span>
	</div>

	<div class="mt-2 flex flex-wrap items-center gap-x-4 gap-y-1 text-xs">
		<span>
			<span class="text-muted-foreground">{t("Web.Log.Summary.TotalDuration")}</span>
			<span class="ml-1 font-medium tabular-nums">
				{formatDuration(entry.duration_ms ?? 0)}
			</span>
		</span>
		<span>
			<span class="text-muted-foreground">{t("Web.Log.Summary.FinishedTasks")}</span>
			<span class="ml-1 font-medium">
				{finishedTasks.length > 0
					? finishedTasks.map((id) => `#${id}`).join(", ")
					: "—"}
			</span>
		</span>
	</div>

	{#if chains.length > 0}
		<div class="border-border/60 mt-2 border-t pt-2">
			<div class="text-muted-foreground mb-1 text-xs">{t("Web.Log.Summary.Chains")}</div>
			<ul class="flex flex-col gap-1 text-xs">
				{#each chains as chain, index (index)}
					<li class="flex flex-wrap items-center gap-x-2 gap-y-0.5">
						<span class="text-muted-foreground font-mono">#{chain.task_id}</span>
						<span class="font-medium">{chain.task_chain || "—"}</span>
						<Badge
							variant={chain.status === "error" ? "destructive" : "secondary"}
							class={cn(
								"h-4 px-1.5 text-[10px]",
								chain.status === "completed" &&
									"bg-emerald-500/15 text-emerald-700 dark:text-emerald-300",
								chain.status === "stopped" &&
									"bg-amber-500/15 text-amber-700 dark:text-amber-300",
							)}
						>
							{statusLabel(chain.status)}
						</Badge>
						{#if chain.duration_ms > 0}
							<span class="text-muted-foreground tabular-nums">
								{formatDuration(chain.duration_ms)}
							</span>
						{/if}
						{#if chain.error_kind}
							<span class="text-destructive font-mono">{chain.error_kind}</span>
						{/if}
					</li>
				{/each}
			</ul>
		</div>
	{/if}
</div>
