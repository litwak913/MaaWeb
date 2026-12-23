<script lang="ts">
	import { navigate } from "sv-router/generated";
	import * as Alert from "$lib/components/ui/alert/index.js";
	import { Badge } from "$lib/components/ui/badge/index.js";
	import { Button, buttonVariants } from "$lib/components/ui/button/index.js";
	import * as Card from "$lib/components/ui/card/index.js";
	import * as DropdownMenu from "$lib/components/ui/dropdown-menu/index.js";
	import * as Empty from "$lib/components/ui/empty/index.js";
	import { Spinner } from "$lib/components/ui/spinner/index.js";
	import ChevronDownIcon from "@lucide/svelte/icons/chevron-down";
	import PlusIcon from "@lucide/svelte/icons/plus";
	import TriangleAlertIcon from "@lucide/svelte/icons/triangle-alert";
	import XIcon from "@lucide/svelte/icons/x";
	import { getStatus } from "$lib/api/status.svelte.js";
	import { ADDABLE_TASK_TYPES, tasksSession } from "$lib/api/tasks.svelte.js";
	import { cn } from "$lib/utils.js";
	import { t, type MessageKey } from "$lib/i18n/index.svelte.js";
	import type { TaskEntry, TaskTypeDescriptor } from "$lib/api/types.js";
	import QueueItem from "./queue-item.svelte";

	const snapshot = $derived(getStatus());
	const running = $derived(tasksSession.running);
	const stopping = $derived(tasksSession.stopping);
	const starting = $derived(tasksSession.starting);
	const saving = $derived(tasksSession.saving);
	const dirty = $derived(tasksSession.dirty);
	const locked = $derived(running);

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

	const addableTypes = $derived.by(() =>
		ADDABLE_TASK_TYPES.map((type) => tasksSession.descriptorFor(type)).filter(
			(descriptor): descriptor is TaskTypeDescriptor => descriptor !== undefined,
		),
	);

	function labelFor(entry: TaskEntry, descriptor: TaskTypeDescriptor | undefined): string {
		if (!descriptor) {
			return entry.type;
		}
		return t(descriptor.label_key as MessageKey);
	}

	function goToConnection(): void {
		tasksSession.dismissConnectionRequired();
		navigate("/settings/connection");
	}
</script>

<Card.Root class="flex h-full min-h-0 flex-col">
	<Card.Header>
		<Card.Title>{t("Web.Tasks.QueueTitle")}</Card.Title>
		<Card.Action>
			{#if dirty}
				<Badge variant="outline">{t("Web.Tasks.Unsaved")}</Badge>
			{/if}
		</Card.Action>
	</Card.Header>

	<Card.Content class="flex min-h-0 flex-1 flex-col gap-2 overflow-hidden px-2 pb-2">
		{#if tasksSession.structureConflict}
			<Alert.Root variant="destructive">
				<TriangleAlertIcon />
				<Alert.Title>{t("Web.Tasks.StructureLockedTitle")}</Alert.Title>
				<Alert.Description>{t("Web.Tasks.StructureLockedDescription")}</Alert.Description>
				<Alert.Action>
					<Button
						variant="ghost"
						size="icon-xs"
						aria-label={t("Web.Tasks.Dismiss")}
						title={t("Web.Tasks.Dismiss")}
						onclick={() => tasksSession.dismissStructureConflict()}
					>
						<XIcon />
					</Button>
				</Alert.Action>
			</Alert.Root>
		{/if}

		{#if locked}
			<p class="text-muted-foreground text-xs">{t("Web.Tasks.QueueLockedHint")}</p>
		{/if}

		<div class="min-h-0 flex-1 overflow-y-auto">
			{#if !tasksSession.loaded}
				<p class="text-muted-foreground p-2 text-sm">{t("Web.Tasks.Loading")}</p>
			{:else if tasksSession.queue.length === 0}
				<Empty.Root class="p-4">
					<Empty.Header>
						<Empty.Title>{t("Web.Tasks.QueueEmpty")}</Empty.Title>
						<Empty.Description>{t("Web.Tasks.QueueEmptyHint")}</Empty.Description>
					</Empty.Header>
				</Empty.Root>
			{:else}
				<ul class="flex flex-col gap-1">
					{#each tasksSession.queue as entry, index (index)}
						<li>
							<QueueItem
								{entry}
								{index}
								total={tasksSession.queue.length}
								selected={tasksSession.selectedIndex === index}
								{locked}
								status={tasksSession.entryStatus(index)}
								isCurrent={tasksSession.currentEntryIndex === index}
								label={labelFor(entry, tasksSession.descriptorFor(entry.type))}
								onselect={() => tasksSession.select(index)}
								onmove={(delta) => tasksSession.moveTask(index, delta)}
								onremove={() => tasksSession.removeTask(index)}
								onenabledchange={(enabled) => tasksSession.setEnabled(index, enabled)}
							/>
						</li>
					{/each}
				</ul>
			{/if}
		</div>
	</Card.Content>

	<Card.Footer class="flex-col items-stretch gap-2">
		<div class="flex flex-wrap items-center gap-x-2 gap-y-1 text-xs">
			<Badge variant={statusKind === "running" ? "default" : "secondary"}>
				{t(statusKey)}
			</Badge>
			{#if running && currentChain}
				<span class="text-muted-foreground min-w-0 truncate">
					{t("Web.Tasks.CurrentChain", { chain: currentChain })}
				</span>
			{/if}
		</div>

		{#if tasksSession.connectionRequired}
			<Alert.Root>
				<TriangleAlertIcon />
				<Alert.Title>{t("Web.Tasks.ConnectionRequiredTitle")}</Alert.Title>
				<Alert.Description>{t("Web.Tasks.ConnectionRequiredDescription")}</Alert.Description>
				<Alert.Action>
					<Button variant="outline" size="sm" onclick={goToConnection}>
						{t("Web.Tasks.GoToConnection")}
					</Button>
				</Alert.Action>
			</Alert.Root>
		{/if}

		<DropdownMenu.Root>
			<DropdownMenu.Trigger
				class={cn(buttonVariants({ variant: "outline" }), "w-full justify-between")}
				disabled={locked || !tasksSession.loaded || !tasksSession.descriptorsLoaded}
			>
				<span class="flex items-center gap-1.5">
					<PlusIcon data-icon="inline-start" />
					{t("TaskQueue.AddTask")}
				</span>
				<ChevronDownIcon data-icon="inline-end" />
			</DropdownMenu.Trigger>
			<DropdownMenu.Content class="max-h-80">
				<DropdownMenu.Group>
					{#each addableTypes as descriptor (descriptor.type)}
						<DropdownMenu.Item onSelect={() => tasksSession.addTask(descriptor.type)}>
							<span class="min-w-0 flex-1 truncate">
								{t(descriptor.label_key as MessageKey)}
							</span>
							{#if descriptor.fields.length === 0}
								<Badge variant="outline">{t("Web.Tasks.JsonAdvanced")}</Badge>
							{/if}
						</DropdownMenu.Item>
					{/each}
				</DropdownMenu.Group>
			</DropdownMenu.Content>
		</DropdownMenu.Root>

		<Button
			variant="secondary"
			class="w-full"
			disabled={!dirty || saving}
			onclick={() => void tasksSession.save()}
		>
			{#if saving}
				<Spinner data-icon="inline-start" />
				{t("Web.Tasks.Saving")}
			{:else}
				{t("Web.Tasks.Save")}
			{/if}
		</Button>

		{#if running}
			<Button
				variant="destructive"
				size="lg"
				class="w-full"
				disabled={stopping}
				onclick={() => void tasksSession.stop()}
			>
				{#if stopping}
					<Spinner data-icon="inline-start" />
					{t("Web.Tasks.Stopping")}
				{:else}
					{t("Common.Stop")}
				{/if}
			</Button>
		{:else}
			<Button
				size="lg"
				class="w-full"
				disabled={starting || !tasksSession.loaded}
				onclick={() => void tasksSession.start()}
			>
				{#if starting}
					<Spinner data-icon="inline-start" />
					{t("Web.Tasks.Starting")}
				{:else}
					{t("TaskQueue.LinkStart")}
				{/if}
			</Button>
		{/if}
	</Card.Footer>
</Card.Root>
