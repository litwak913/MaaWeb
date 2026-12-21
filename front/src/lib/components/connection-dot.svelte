<script lang="ts">
	import { navigate } from "sv-router/generated";
	import { ws } from "$lib/api/ws.svelte.js";
	import { cn } from "$lib/utils.js";

	// 顶栏连接状态点（Q6）：绿=在线、黄=重连中、灰=离线/未授权；点击跳 Debug 页
	const meta = $derived.by(() => {
		switch (ws.connection) {
			case "online":
				return { cls: "bg-emerald-500", label: "已连接" };
			case "connecting":
			case "reconnecting":
				return { cls: "animate-pulse bg-amber-500", label: "重连中" };
			case "offline":
				return { cls: "bg-muted-foreground/40", label: "离线" };
			case "unauthorized":
				return { cls: "bg-muted-foreground/40", label: "未授权" };
		}
	});
</script>

<button
	type="button"
	onclick={() => navigate("/debug")}
	title={meta.label}
	aria-label={`连接状态：${meta.label}`}
	class="mx-2 flex size-6 shrink-0 items-center justify-center rounded-md outline-none
		focus-visible:ring-ring/50 focus-visible:ring-2"
>
	<span class={cn("inline-block size-2 rounded-full", meta.cls)}></span>
</button>
