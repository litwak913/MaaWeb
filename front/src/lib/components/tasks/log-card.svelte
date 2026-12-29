<script lang="ts">
	import { Badge } from "$lib/components/ui/badge/index.js";
	import { formatClock, t, tm } from "$lib/i18n/index.svelte.js";
	import { cn } from "$lib/utils.js";
	import {
		usesParamsSummary,
		type LogEntry,
		type LogLevel,
	} from "$lib/api/run-log.svelte.js";
	import { formatDuration } from "$lib/tasks/log-format.js";
	import { formatSubtask, recruitLogTags } from "$lib/tasks/subtask-log.js";

	let { entry }: { entry: LogEntry } = $props();

	const LEVEL_DOT: Record<LogLevel, string> = {
		info: "bg-sky-500",
		success: "bg-emerald-500",
		warning: "bg-amber-500",
		error: "bg-destructive",
	};

	const LEVEL_TEXT: Record<LogLevel, string> = {
		info: "text-foreground",
		success: "text-emerald-600 dark:text-emerald-400",
		warning: "text-amber-600 dark:text-amber-400",
		error: "text-destructive",
	};

	const isChain = $derived(entry.action !== undefined);
	const isChainExtra = $derived(entry.action === "extra");
	const isRawSubtask = $derived(entry.message.key === "Web.Log.Kind.core_event");

	function isRecord(value: unknown): value is Record<string, unknown> {
		return typeof value === "object" && value !== null && !Array.isArray(value);
	}

	function formatParamValue(value: unknown): string {
		if (typeof value === "string") {
			return value;
		}
		if (typeof value === "number" || typeof value === "boolean") {
			return String(value);
		}
		if (Array.isArray(value)) {
			return value
				.map((item) =>
					typeof item === "object" && item !== null ? JSON.stringify(item) : String(item),
				)
				.join(", ");
		}
		if (typeof value === "object" && value !== null) {
			return JSON.stringify(value);
		}
		return "";
	}

	const paramsSummary = $derived.by(() => {
		if (!isChainExtra && !usesParamsSummary(entry.kind)) {
			return "";
		}
		const parts: string[] = [];
		for (const [key, value] of Object.entries(entry.params)) {
			if (value === undefined || value === null || value === "") {
				continue;
			}
			const text = formatParamValue(value);
			if (text.length > 0) {
				parts.push(`${key}: ${text}`);
			}
		}
		return parts.join(" · ");
	});

	interface DropStat {
		itemId: string;
		itemName: string;
		quantity: number;
		addQuantity: number;
	}

	const stageDrops = $derived.by(() => {
		const params = entry.params;
		const stage = isRecord(params.stage) ? params.stage : undefined;
		const stageCode = typeof stage?.stageCode === "string" ? stage.stageCode : "";
		const statsRaw = Array.isArray(params.stats) ? params.stats : [];
		const stats: DropStat[] = [];
		for (const item of statsRaw) {
			if (!isRecord(item)) {
				continue;
			}
			const itemId = typeof item.itemId === "string" ? item.itemId : "";
			const rawName = typeof item.itemName === "string" ? item.itemName : "";
			const itemName =
				rawName === "furni" ? t("Asst.Drop.Furniture") : rawName || itemId;
			stats.push({
				itemId,
				itemName,
				quantity: typeof item.quantity === "number" ? item.quantity : 0,
				addQuantity: typeof item.addQuantity === "number" ? item.addQuantity : 0,
			});
		}
		// 对齐 WPF：先按新增数量降序，再按总数量降序
		stats.sort((a, b) => b.addQuantity - a.addQuantity || b.quantity - a.quantity);
		const stars = typeof params.stars === "number" ? params.stars : undefined;
		const curTimes =
			typeof params.cur_times === "number" && params.cur_times > 0 ? params.cur_times : undefined;
		const annihilation =
			Array.isArray(params.annihilation_weekly_process) &&
			params.annihilation_weekly_process.length === 2 &&
			typeof params.annihilation_weekly_process[0] === "number" &&
			typeof params.annihilation_weekly_process[1] === "number"
				? t("Web.Log.Drop.WeeklyProgress", params.annihilation_weekly_process)
				: undefined;
		return { stageCode, stats, stars, curTimes, annihilation };
	});

	const tags = $derived(recruitLogTags(entry));
	const recruitResult = $derived.by(() => {
		const params = entry.params;
		const level = typeof params.level === "number" ? params.level : 0;
		// 保留 Stub 的扁平干员列表；Native 组合下的候选干员详情留给 P2。
		const rawOpers = Array.isArray(params.opers) ? params.opers : [];
		const opers: { name: string; level?: number }[] = [];
		for (const oper of rawOpers) {
			if (typeof oper === "string") {
				opers.push({ name: oper });
			} else if (isRecord(oper)) {
				const name = typeof oper.name === "string" ? oper.name : "";
				const operLevel = typeof oper.level === "number" ? oper.level : undefined;
				if (name || operLevel !== undefined) {
					opers.push({
						name,
						...(operLevel !== undefined ? { level: operLevel } : {}),
					});
				}
			}
		}
		return { level, opers, rare: level >= 5 };
	});
</script>

{#snippet tagBadges()}
	{#each tags as tag, index (index)}
		<Badge variant="secondary">{tag}</Badge>
	{/each}
{/snippet}

{#if isChain}
	{#if isChainExtra}
		<div class="flex items-start gap-2 px-2 py-1 text-xs">
			<span class="text-muted-foreground shrink-0 font-mono tabular-nums">
				{formatClock(entry.at)}
			</span>
			<span class={cn("mt-1.5 size-1.5 shrink-0 rounded-full", LEVEL_DOT[entry.level])}></span>
			<div class="min-w-0 flex-1">
				<div class="text-muted-foreground flex flex-wrap items-center gap-x-1.5">
					<span>{tm(entry.message)}</span>
					{#if entry.task_chain}
						<span class="font-mono">{entry.task_chain}</span>
					{/if}
				</div>
				{#if entry.what}
					<div class="mt-0.5 break-words text-foreground">{entry.what}</div>
				{/if}
				{#if entry.why}
					<div class="text-muted-foreground break-words">{entry.why}</div>
				{/if}
				{#if paramsSummary}
					<div class="text-muted-foreground mt-0.5 break-words opacity-80">
						{paramsSummary}
					</div>
				{/if}
			</div>
		</div>
	{:else}
		<div class="flex items-center gap-2 py-2 text-xs">
			<span class="text-muted-foreground shrink-0 font-mono tabular-nums">
				{formatClock(entry.at)}
			</span>
			<div class="bg-border h-px min-w-2 flex-1"></div>
			<div class={cn("flex shrink-0 items-center gap-1.5 font-medium", LEVEL_TEXT[entry.level])}>
				{#if entry.task_chain}
					<span class="font-mono">{entry.task_chain}</span>
				{/if}
				<span>{tm(entry.message)}</span>
				{#if entry.duration_ms !== undefined}
					<span class="text-muted-foreground font-normal tabular-nums">
						{formatDuration(entry.duration_ms)}
					</span>
				{/if}
				{#if entry.error_kind}
					<Badge variant="destructive" class="h-4 px-1.5 text-[10px]">
						{entry.error_kind}
					</Badge>
				{/if}
			</div>
			<div class="bg-border h-px min-w-2 flex-1"></div>
		</div>
	{/if}
{:else if entry.kind === "stage_drops"}
	<div class="bg-muted/20 ring-border/70 flex items-start gap-2 rounded-md px-2 py-1.5 ring-1">
		<span class="text-muted-foreground shrink-0 font-mono text-xs leading-5 tabular-nums">
			{formatClock(entry.at)}
		</span>
		<div class="min-w-0 flex-1">
			<div class="flex flex-wrap items-center gap-1.5 text-sm">
				<span class={cn("font-medium", LEVEL_TEXT[entry.level])}>{tm(entry.message)}</span>
				{#if stageDrops.stageCode}
					<Badge variant="secondary" class="h-4 px-1.5 font-mono text-[10px]">
						{stageDrops.stageCode}
					</Badge>
				{/if}
				{#if stageDrops.stars !== undefined && stageDrops.stars > 0}
					<span
						class="text-amber-500"
						aria-label={t("Web.Task.Field.StarLevel", { level: stageDrops.stars })}
					>
						{"★".repeat(Math.min(6, Math.max(0, Math.floor(stageDrops.stars))))}
					</span>
				{/if}
				{#if stageDrops.curTimes !== undefined}
					<span class="text-muted-foreground text-xs">
						{t("Web.Log.Drop.CurTimes", { count: stageDrops.curTimes })}
					</span>
				{/if}
				{#if stageDrops.annihilation}
					<Badge variant="outline" class="h-4 px-1.5 font-mono text-[10px]">
						{stageDrops.annihilation}
					</Badge>
				{/if}
			</div>
			<div class="mt-1 flex flex-wrap items-center gap-x-3 gap-y-0.5 text-xs">
				{#if stageDrops.stats.length > 0}
					{#each stageDrops.stats as drop, index (index)}
						<span class="whitespace-nowrap">
							<span class="text-foreground">{drop.itemName}</span>
							<span class="text-muted-foreground"> ×{drop.quantity}</span>
							{#if drop.addQuantity > 0}
								<span class="text-emerald-600 dark:text-emerald-400">
									(+{drop.addQuantity})
								</span>
							{/if}
						</span>
					{/each}
				{:else}
					<span class="text-muted-foreground">{t("Asst.Drop.NoDrop")}</span>
				{/if}
			</div>
		</div>
	</div>
{:else if entry.kind === "recruit_result"}
	<div
		class={cn(
			"flex items-start gap-2 rounded-md px-2 py-1.5 ring-1",
			recruitResult.rare
				? "bg-emerald-500/5 ring-emerald-500/50"
				: "bg-muted/20 ring-border/70",
		)}
	>
		<span class="text-muted-foreground shrink-0 font-mono text-xs leading-5 tabular-nums">
			{formatClock(entry.at)}
		</span>
		<div class="min-w-0 flex-1">
			<div class="flex flex-wrap items-center gap-1.5 text-sm">
				<span
					class={cn(
						"font-medium",
						recruitResult.rare
							? "font-semibold text-emerald-600 dark:text-emerald-400"
							: LEVEL_TEXT[entry.level],
					)}
				>
					{tm(entry.message)}
				</span>
				{#if recruitResult.level > 0}
					<span
						class={cn(
							"text-xs font-semibold",
							recruitResult.rare ? "text-amber-500" : "text-muted-foreground",
						)}
					>
						{t("Web.Task.Field.StarLevel", { level: recruitResult.level })}
					</span>
				{/if}
				{@render tagBadges()}
			</div>
			{#if recruitResult.opers.length > 0}
				<div class="mt-1 flex flex-wrap gap-1 text-xs">
					{#each recruitResult.opers as oper, index (index)}
						<span
							class={cn(
								"rounded px-1.5 py-0.5",
								recruitResult.rare
									? "bg-emerald-500/10 text-emerald-700 dark:text-emerald-300"
									: "bg-secondary text-secondary-foreground",
							)}
						>
							{#if oper.name}{oper.name}{/if}
							{#if oper.level !== undefined}
								<span class="ml-1 opacity-70">
									{t("Web.Log.Recruit.OperatorLevel", { level: oper.level })}
								</span>
							{/if}
						</span>
					{/each}
				</div>
			{/if}
		</div>
	</div>
{:else if isRawSubtask}
	<div class="flex items-start gap-2 px-2 py-1.5">
		<span class="text-muted-foreground shrink-0 font-mono text-xs leading-5 tabular-nums">
			{formatClock(entry.at)}
		</span>
		<span class={cn("mt-1.5 size-1.5 shrink-0 rounded-full", LEVEL_DOT[entry.level])}></span>
		<div class="min-w-0 flex-1">
			<div class={cn("text-sm break-words", LEVEL_TEXT[entry.level])}>
				{entry.what ?? entry.kind}
			</div>
			{#if entry.why}
				<div class="text-muted-foreground mt-0.5 text-xs break-words">{entry.why}</div>
			{/if}
		</div>
	</div>
{:else}
	<div class="flex items-start gap-2 px-2 py-1.5">
		<span class="text-muted-foreground shrink-0 font-mono text-xs leading-5 tabular-nums">
			{formatClock(entry.at)}
		</span>
		<span class={cn("mt-1.5 size-1.5 shrink-0 rounded-full", LEVEL_DOT[entry.level])}></span>
		<div class="min-w-0 flex-1">
			<div class={cn("text-sm break-words", LEVEL_TEXT[entry.level])}>
				{formatSubtask(entry)}
			</div>
			{#if tags.length > 0}
				<div class="mt-1 flex flex-wrap gap-1">
					{@render tagBadges()}
				</div>
			{:else if entry.kind === "recruit_tags_detected" || entry.kind === "recruit_tags_selected"}
				<div class="text-muted-foreground text-xs">
					{t(entry.kind === "recruit_tags_detected" ? "Asst.Recruit.IdentifyTheMistakes" : "Asst.Drop.NoDrop")}
				</div>
			{/if}
			{#if paramsSummary}
				<div class="text-muted-foreground mt-0.5 text-xs break-words">{paramsSummary}</div>
			{/if}
		</div>
	</div>
{/if}
