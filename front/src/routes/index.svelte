<script lang="ts">
	import * as Card from "$lib/components/ui/card/index.js";
	import { Badge } from "$lib/components/ui/badge/index.js";
	import { Button } from "$lib/components/ui/button/index.js";
	import { Spinner } from "$lib/components/ui/spinner/index.js";
	import { getStatus } from "$lib/api/status.svelte.js";
	import { tasksSession } from "$lib/api/tasks.svelte.js";
	import { t, type MessageKey } from "$lib/i18n/index.svelte.js";
	import type { TaskEntry, TaskTypeDescriptor } from "$lib/api/types.js";

	// 006 薄壳：snapshot 状态行 + Start/Stop + 只读队列（007 重排三栏）
	const snapshot = $derived(getStatus());
	const running = $derived(tasksSession.running);
	const stopping = $derived(tasksSession.stopping);
	const starting = $derived(tasksSession.starting);
	const statusKind = $derived<"idle" | "connected" | "running">(
		running ? "running" : snapshot?.connected ? "connected" : "idle",
	);
	const statusKey = $derived<MessageKey>(
		statusKind === "running"
			? "Web.Tasks.Status.Running"
			: statusKind === "connected"
				? "Web.Tasks.Status.Connected"
				: "Web.Tasks.Status.Idle",
	);
	const currentChain = $derived(tasksSession.currentChain ?? snapshot?.current_chain ?? null);

	$effect(() => {
		void tasksSession.ensureLoaded();
	});

	function labelFor(entry: TaskEntry, descriptor: TaskTypeDescriptor | undefined): string {
		if (!descriptor) {
			return entry.type;
		}
		return t(descriptor.label_key as MessageKey);
	}
</script>

<div class="mx-auto flex max-w-3xl flex-col gap-4 p-4">
	<Card.Root>
		<Card.Header>
			<Card.Title>{t("TaskQueue.Farming")}</Card.Title>
		</Card.Header>
		<Card.Content class="flex flex-col gap-3">
			<div class="flex flex-wrap items-center gap-x-3 gap-y-1 text-sm">
				<Badge variant={statusKind === "running" ? "default" : "secondary"}>
					{t(statusKey)}
				</Badge>
				{#if running && currentChain}
					<span class="text-muted-foreground">
						{t("Web.Tasks.CurrentChain", { chain: currentChain })}
					</span>
				{/if}
			</div>
			<div class="flex flex-wrap gap-2">
				{#if running}
					<Button
						variant="destructive"
						disabled={stopping}
						onclick={() => void tasksSession.stop()}
					>
						{#if stopping}
							<Spinner data-icon="inline-start" />
							{t("Web.Tasks.Stopping")}
						{:else}
							{t("Web.Tasks.Stop")}
						{/if}
					</Button>
				{:else}
					<Button disabled={starting} onclick={() => void tasksSession.start()}>
						{#if starting}
							<Spinner data-icon="inline-start" />
							{t("Web.Tasks.Starting")}
						{:else}
							{t("Web.Tasks.Start")}
						{/if}
					</Button>
				{/if}
			</div>
		</Card.Content>
	</Card.Root>

	<Card.Root>
		<Card.Header>
			<Card.Title>{t("Web.Tasks.QueueTitle")}</Card.Title>
			<Card.Action>
				{#if tasksSession.dirty}
					<Badge variant="outline">{t("Web.Tasks.Unsaved")}</Badge>
				{/if}
			</Card.Action>
		</Card.Header>
		<Card.Content>
			{#if !tasksSession.loaded}
				<p class="text-muted-foreground text-sm">{t("Web.Tasks.Loading")}</p>
			{:else if tasksSession.queue.length === 0}
				<p class="text-muted-foreground text-sm">{t("Web.Tasks.QueueEmpty")}</p>
			{:else}
				<ul class="divide-y rounded-md border">
					{#each tasksSession.queue as entry, index (index)}
						<li class="flex items-center gap-3 px-3 py-2 text-sm">
							<span class="text-muted-foreground w-5 shrink-0 tabular-nums">
								{index + 1}
							</span>
							<span class="min-w-0 flex-1 truncate">
								{labelFor(entry, tasksSession.descriptorFor(entry.type))}
							</span>
							<Badge variant={entry.enabled ? "secondary" : "outline"}>
								{entry.enabled
									? t("Web.Tasks.Enabled")
									: t("Web.Tasks.Disabled")}
							</Badge>
						</li>
					{/each}
				</ul>
			{/if}
		</Card.Content>
	</Card.Root>
</div>
