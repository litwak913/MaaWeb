<script lang="ts">
	import { Button } from "$lib/components/ui/button/index.js";
	import KeyRoundIcon from "@lucide/svelte/icons/key-round";
	import { setToken } from "$lib/api/token.js";
	import { probeAuth } from "$lib/api/client.js";
	import { t, tm, type Message } from "$lib/i18n/index.svelte.js";

	// 门页自持探针闭环（Q10）：提交 → 存储 → 重探 → ok 才放行；
	// App 收到 resolved 后启动/恢复 WS
	let { onresolved }: { onresolved: () => void } = $props();

	let value = $state("");
	// 存消息键而非已渲染文本：运行时切换语言时错误提示同步刷新
	let error = $state<Message | null>(null);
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
		error = null;
		setToken(token);
		const result = await probeAuth();
		if (result === "ok") {
			onresolved();
			return;
		}
		if (result === "unauthorized") {
			setToken("");
			error = { key: "Web.Auth.Error.InvalidToken" };
		} else {
			error = { key: "Web.Auth.Error.Unreachable" };
		}
		busy = false;
	}
</script>

<div class="bg-background flex min-h-svh items-center justify-center p-4">
	<form onsubmit={submit} class="w-full max-w-sm space-y-4">
		<div class="flex flex-col items-center gap-2 text-center">
			<KeyRoundIcon class="text-muted-foreground size-10" />
			<h1 class="text-xl font-semibold">{t("Web.Auth.Title")}</h1>
			<p class="text-muted-foreground text-sm">{t("Web.Auth.Description")}</p>
		</div>
		<input
			type="password"
			autocomplete="off"
			bind:this={inputEl}
			placeholder={t("Web.Auth.TokenPlaceholder")}
			aria-label={t("Web.Auth.TokenPlaceholder")}
			bind:value
			class="border-input bg-background shadow-xs flex h-9 w-full rounded-md border px-3 py-1 text-sm
				placeholder:text-muted-foreground focus-visible:border-ring focus-visible:ring-ring/50 focus-visible:outline-none"
		/>
		{#if error}
			<p class="text-destructive text-center text-sm">{tm(error)}</p>
		{/if}
		<Button type="submit" class="w-full" disabled={busy}>
			{busy ? t("Web.Auth.Verifying") : t("Web.Auth.Submit")}
		</Button>
	</form>
</div>
