<script lang="ts">
	import { Button } from "$lib/components/ui/button/index.js";
	import KeyRoundIcon from "@lucide/svelte/icons/key-round";
	import { setToken } from "$lib/api/token.js";
	import { probeAuth } from "$lib/api/client.js";

	// 门页自持探针闭环（Q10）：提交 → 存储 → 重探 → ok 才放行；
	// App 收到 resolved 后启动/恢复 WS
	let { onresolved }: { onresolved: () => void } = $props();

	let value = $state("");
	let error = $state("");
	let busy = $state(false);
	let inputEl: HTMLInputElement | null = $state(null);

	// 门页无其他可交互元素，打开即聚焦输入框（autofocus 过不了 a11y 检查）
	$effect(() => {
		inputEl?.focus();
	});

	async function submit(event: SubmitEvent) {
		event.preventDefault();
		const token = value.trim();
		if (!token || busy) {
			return;
		}
		busy = true;
		error = "";
		setToken(token);
		const result = await probeAuth();
		if (result === "ok") {
			onresolved();
			return;
		}
		if (result === "unauthorized") {
			setToken("");
			error = "令牌无效，请检查后重试";
		} else {
			error = "无法连接服务，请确认 daemon 是否在运行";
		}
		busy = false;
	}
</script>

<div class="bg-background flex min-h-svh items-center justify-center p-4">
	<form onsubmit={submit} class="w-full max-w-sm space-y-4">
		<div class="flex flex-col items-center gap-2 text-center">
			<KeyRoundIcon class="text-muted-foreground size-10" />
			<h1 class="text-xl font-semibold">MaaWeb 需要访问令牌</h1>
			<p class="text-muted-foreground text-sm">
				远程访问须提供令牌，见 daemon 端 <code>maaweb.json</code> 的
				<code>listen.token</code> 或启动参数
			</p>
		</div>
		<input
			type="password"
			autocomplete="off"
			bind:this={inputEl}
			placeholder="访问令牌"
			aria-label="访问令牌"
			bind:value
			class="border-input bg-background shadow-xs flex h-9 w-full rounded-md border px-3 py-1 text-sm
				placeholder:text-muted-foreground focus-visible:border-ring focus-visible:ring-ring/50 focus-visible:outline-none"
		/>
		{#if error}
			<p class="text-destructive text-center text-sm">{error}</p>
		{/if}
		<Button type="submit" class="w-full" disabled={busy}>
			{busy ? "验证中…" : "连接"}
		</Button>
	</form>
</div>
