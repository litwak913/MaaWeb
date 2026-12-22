<script lang="ts">
	import { untrack } from "svelte";
	import { Badge } from "$lib/components/ui/badge/index.js";
	import * as Card from "$lib/components/ui/card/index.js";
	import * as Empty from "$lib/components/ui/empty/index.js";
	import * as Field from "$lib/components/ui/field/index.js";
	import { Textarea } from "$lib/components/ui/textarea/index.js";
	import { tasksSession } from "$lib/api/tasks.svelte.js";
	import { t, type MessageKey } from "$lib/i18n/index.svelte.js";

	const entry = $derived(tasksSession.selectedEntry);
	const descriptor = $derived(entry ? tasksSession.descriptorFor(entry.type) : undefined);
	const title = $derived(
		entry
			? descriptor
				? t(descriptor.label_key as MessageKey)
				: entry.type
			: t("TaskQueue.TaskSettings"),
	);

	// 007 占位：原始 JSON 编辑（008 替换为 descriptor 驱动的结构化表单；
	// 同时保留作为 fields:[] 类型的整 params JSON 编辑器）。
	let draft = $state("");
	let error = $state<MessageKey | null>(null);
	let syncedIndex: number | null = null;
	let syncedSnapshot = "";

	$effect(() => {
		const currentIndex = tasksSession.selectedIndex;
		const currentEntry = tasksSession.selectedEntry;
		if (!currentEntry || currentIndex === null) {
			draft = "";
			error = null;
			syncedIndex = null;
			syncedSnapshot = "";
			return;
		}
		const snapshot = JSON.stringify(currentEntry.params);
		const lastIndex = untrack(() => syncedIndex);
		const lastSnapshot = untrack(() => syncedSnapshot);
		if (currentIndex !== lastIndex || snapshot !== lastSnapshot) {
			draft = JSON.stringify(currentEntry.params, null, 2);
			error = null;
			syncedIndex = currentIndex;
			syncedSnapshot = snapshot;
		}
	});

	function handleInput(value: string): void {
		draft = value;
		const currentIndex = tasksSession.selectedIndex;
		if (currentIndex === null || !tasksSession.selectedEntry) {
			return;
		}
		let parsed: unknown;
		try {
			parsed = JSON.parse(value);
		} catch {
			error = "Web.Tasks.ParamsJsonInvalid";
			return;
		}
		if (parsed === null || typeof parsed !== "object" || Array.isArray(parsed)) {
			error = "Web.Tasks.ParamsJsonObject";
			return;
		}
		error = null;
		const record = parsed as Record<string, unknown>;
		tasksSession.setParams(currentIndex, record);
		syncedIndex = currentIndex;
		syncedSnapshot = JSON.stringify(record);
	}
</script>

<Card.Root class="flex h-full min-h-0 flex-col">
	<Card.Header>
		<Card.Title>{title}</Card.Title>
		{#if entry}
			<Card.Description>
				<span class="font-mono">{entry.type}</span>
				{#if descriptor && descriptor.fields.length === 0}
					<Badge variant="outline" class="ml-2">{t("Web.Tasks.JsonAdvanced")}</Badge>
				{/if}
			</Card.Description>
		{/if}
	</Card.Header>

	<Card.Content class="min-h-0 flex-1 overflow-y-auto">
		{#if !tasksSession.loaded}
			<p class="text-muted-foreground text-sm">{t("Web.Tasks.Loading")}</p>
		{:else if !entry}
			<Empty.Root>
				<Empty.Header>
					<Empty.Title>{t("Web.Tasks.SelectTask")}</Empty.Title>
				</Empty.Header>
			</Empty.Root>
		{:else}
			<Field.FieldGroup>
				<Field.Field data-invalid={error !== null}>
					<Field.FieldLabel for="task-params-json">
						{t("Web.Tasks.ParamsJsonLabel")}
					</Field.FieldLabel>
					<Textarea
						id="task-params-json"
						value={draft}
						oninput={(event) => handleInput(event.currentTarget.value)}
						aria-invalid={error !== null}
						rows={14}
						spellcheck={false}
						class="font-mono text-xs"
					/>
					{#if error}
						<Field.FieldError>{t(error)}</Field.FieldError>
					{:else}
						<Field.FieldDescription>{t("Web.Tasks.ParamsJsonHint")}</Field.FieldDescription>
					{/if}
				</Field.Field>
			</Field.FieldGroup>
		{/if}
	</Card.Content>
</Card.Root>
