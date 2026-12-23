<script lang="ts">
	import { tick } from "svelte";
	import { Button } from "$lib/components/ui/button/index.js";
	import * as Dialog from "$lib/components/ui/dialog/index.js";
	import * as Field from "$lib/components/ui/field/index.js";
	import { Input } from "$lib/components/ui/input/index.js";
	import { t } from "$lib/i18n/index.svelte.js";
	import { normalizeTaskName } from "$lib/tasks/task-entry.js";
	import type { TaskEntry } from "$lib/api/types.js";

	let {
		open = $bindable(false),
		entry,
		typeLabel,
		locked,
		onconfirm,
	}: {
		open?: boolean;
		entry: TaskEntry | null;
		typeLabel: string;
		locked: boolean;
		onconfirm: (name: string) => void;
	} = $props();

	let value = $state("");
	let inputEl: HTMLInputElement | null = $state(null);

	$effect(() => {
		if (!open) {
			return;
		}
		value = entry?.name ?? "";
		void tick().then(() => {
			inputEl?.focus();
			inputEl?.select();
		});
	});

	function handleSubmit(event: SubmitEvent): void {
		event.preventDefault();
		if (locked) {
			return;
		}
		onconfirm(normalizeTaskName(value));
		open = false;
	}
</script>

<Dialog.Root bind:open>
	<Dialog.Content showCloseButton={false}>
		<form class="flex flex-col gap-4" onsubmit={handleSubmit}>
			<Dialog.Header>
				<Dialog.Title>{t("TaskQueue.RenameTask")}</Dialog.Title>
				<Dialog.Description>{t("Web.Tasks.RenameHint")}</Dialog.Description>
			</Dialog.Header>
			<Field.FieldGroup>
				<Field.Field data-disabled={locked}>
					<Field.FieldLabel for="rename-task-name">{t("Web.Tasks.TaskName")}</Field.FieldLabel>
					<Input
						id="rename-task-name"
						bind:ref={inputEl}
						bind:value
						placeholder={typeLabel}
						disabled={locked}
					/>
				</Field.Field>
			</Field.FieldGroup>
			<Dialog.Footer>
				<Button type="button" variant="outline" onclick={() => (open = false)}>
					{t("Common.Cancel")}
				</Button>
				<Button type="submit" disabled={locked}>{t("Common.Ok")}</Button>
			</Dialog.Footer>
		</form>
	</Dialog.Content>
</Dialog.Root>
