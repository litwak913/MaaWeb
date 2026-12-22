<script lang="ts">
	import { untrack } from "svelte";
	import { Button } from "$lib/components/ui/button/index.js";
	import { cn } from "$lib/utils.js";
	import { ws } from "$lib/api/ws.svelte.js";
	import { getStatus, refreshStatus } from "$lib/api/status.svelte.js";
	import type { StatusSnapshot } from "$lib/api/types.js";
	import type { WsEventType } from "$lib/api/types.js";
	import { formatClock, t } from "$lib/i18n/index.svelte.js";

	// 环形缓冲（Q8）：上限 200 丢最旧，1s 心跳下足够；虚拟滚动留 M3 日志页
	const BUFFER_LIMIT = 200;

	interface DebugEvent {
		id: number;
		type: WsEventType;
		data: unknown;
		at: Date;
	}

	const typeList: WsEventType[] = [
		"connection",
		"task_chain",
		"subtask",
		"async_call",
		"completed",
		"heartbeat",
	];

	const TYPE_STYLES: Record<WsEventType, string> = {
		heartbeat: "bg-muted text-muted-foreground",
		connection: "bg-blue-500/15 text-blue-600 dark:text-blue-400",
		task_chain: "bg-violet-500/15 text-violet-600 dark:text-violet-400",
		subtask: "bg-foreground/10 text-foreground",
		async_call: "bg-amber-500/15 text-amber-600 dark:text-amber-400",
		completed: "bg-emerald-500/15 text-emerald-600 dark:text-emerald-400",
	};

	const buffer = $state<DebugEvent[]>([]);
	const enabled = $state<Record<WsEventType, boolean>>({
		connection: true,
		task_chain: true,
		subtask: true,
		async_call: true,
		completed: true,
		heartbeat: false, // Q8：默认折叠，只显计数
	});
	let heartbeatCount = $state(0);
	let nextId = 0;
	let scrollEl: HTMLDivElement | null = $state(null);

	const visible = $derived(buffer.filter((event) => enabled[event.type]));
	const snapshot = $derived(getStatus()) as StatusSnapshot | null;

	// 全量订阅（Q3：typed onAny）
	$effect(() => {
		return ws.onAny((frame) => {
			if (frame.type === "heartbeat") {
				heartbeatCount += 1;
			}
			buffer.push({
				id: nextId++,
				type: frame.type,
				data: frame.data,
				at: new Date(),
			});
			if (buffer.length > BUFFER_LIMIT) {
				buffer.splice(0, buffer.length - BUFFER_LIMIT);
			}
		});
	});

	// 001 背压原则：日志类事件前端重连即清——只在"进入 online 的边沿"清一次。
	// 清理必须 untrack：若让 buffer/heartbeatCount 成为依赖，每次心跳 push 都会
	// 重跑本 effect 把缓冲清空，列表将永远为空（实测踩过的坑）
	let wasOnline = false;
	$effect(() => {
		const online = ws.connection === "online";
		const entered = online && !wasOnline;
		wasOnline = online;
		if (entered) {
			untrack(() => {
				buffer.splice(0, buffer.length);
				heartbeatCount = 0;
			});
		}
	});

	// 滚动跟随：用户贴近底部时自动跟随，上翻浏览时不打扰
	$effect(() => {
		visible.length;
		const el = scrollEl;
		if (!el) {
			return;
		}
		const nearBottom = el.scrollHeight - el.scrollTop - el.clientHeight < 48;
		if (nearBottom) {
			queueMicrotask(() => el.scrollTo({ top: el.scrollHeight }));
		}
	});

	function clearBuffer() {
		buffer.splice(0, buffer.length);
	}
</script>

<div class="space-y-3 p-4">
	<div class="flex flex-wrap items-center gap-2">
		<h1 class="mr-auto text-lg font-semibold">{t("Web.Debug.Title")}</h1>
		<span class="text-muted-foreground font-mono text-xs">
			{ws.connection} · webui v{snapshot?.webui_version ?? "—"} · core:
			{snapshot?.core_loaded
				? (snapshot.core_version ?? "?")
				: t("Web.Debug.CoreNotLoaded")}
		</span>
		<Button variant="outline" size="sm" onclick={() => void refreshStatus()}>
			{t("Web.Debug.RefreshSnapshot")}
		</Button>
		<Button variant="ghost" size="sm" onclick={clearBuffer}>{t("Common.Clear")}</Button>
	</div>

	<div class="flex flex-wrap gap-1.5">
		{#each typeList as type (type)}
			<button
				type="button"
				onclick={() => (enabled[type] = !enabled[type])}
				aria-pressed={enabled[type]}
				class={cn(
					"rounded-full border px-2.5 py-0.5 font-mono text-xs transition-colors",
					enabled[type]
						? "bg-secondary text-secondary-foreground"
						: "text-muted-foreground hover:bg-secondary/60"
				)}
			>
				{type}{type === "heartbeat" ? ` · ${heartbeatCount}` : ""}
			</button>
		{/each}
	</div>

	<div
		bind:this={scrollEl}
		class="bg-card max-h-[65vh] overflow-y-auto rounded-lg border font-mono text-xs"
	>
		{#each visible as event (event.id)}
			<div class="flex items-start gap-2 border-b px-3 py-1.5 last:border-b-0">
				<span class="text-muted-foreground shrink-0 tabular-nums">
					{formatClock(event.at)}
				</span>
				<span class={cn("shrink-0 rounded px-1.5", TYPE_STYLES[event.type])}>{event.type}</span>
				<span class="text-muted-foreground min-w-0 break-all">{JSON.stringify(event.data)}</span>
			</div>
		{:else}
			<p class="text-muted-foreground p-3 font-sans text-sm">
				{t("Web.Debug.Waiting")}
			</p>
		{/each}
	</div>
</div>
