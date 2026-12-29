<script lang="ts">
	import { Badge } from "$lib/components/ui/badge/index.js";
	import { t } from "$lib/i18n/index.svelte.js";
	import { formatDuration } from "$lib/tasks/log-format.js";

	let {
		duration,
		error,
	}: {
		duration?: number;
		error?: string | null;
	} = $props();
</script>

{#if duration !== undefined}
	<Badge variant="outline">{formatDuration(duration)}</Badge>
{/if}
{#if error}
	{#if error === "OutOfMemory"}
		<span class="text-destructive">{t("Web.Log.ChainError.OutOfMemory")}</span>
	{:else if error === "GpuDeviceRemoved"}
		<span class="text-destructive">{t("Web.Log.ChainError.GpuDeviceRemoved")}</span>
	{/if}
	<Badge variant="destructive" class="h-auto max-w-full whitespace-normal">
		<span class="min-w-0 wrap-anywhere">{error}</span>
	</Badge>
{/if}
