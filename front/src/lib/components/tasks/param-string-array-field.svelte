<script lang="ts">
	import { Badge } from "$lib/components/ui/badge/index.js";
	import { Button } from "$lib/components/ui/button/index.js";
	import * as InputGroup from "$lib/components/ui/input-group/index.js";
	import XIcon from "@lucide/svelte/icons/x";
	import { t } from "$lib/i18n/index.svelte.js";

	let {
		value,
		disabled,
		inputId,
		invalid,
		onchange,
	}: {
		value: unknown;
		disabled: boolean;
		inputId: string;
		invalid: boolean;
		onchange: (value: unknown) => void;
	} = $props();

	const tags = $derived(
		Array.isArray(value)
			? value.filter((item): item is string => typeof item === "string")
			: [],
	);

	let newTag = $state("");

	function addTags(): void {
		if (disabled) {
			return;
		}
		const pieces = newTag
			.split(/[;；\n]+/)
			.map((piece) => piece.trim())
			.filter(Boolean);
		if (pieces.length > 0) {
			const next = [...tags];
			for (const piece of pieces) {
				if (!next.includes(piece)) {
					next.push(piece);
				}
			}
			if (next.length !== tags.length) {
				onchange(next);
			}
		}
		newTag = "";
	}

	function removeTag(index: number): void {
		if (disabled) {
			return;
		}
		onchange(tags.filter((_, current) => current !== index));
	}

	function handleKeydown(event: KeyboardEvent): void {
		if (event.isComposing) {
			return;
		}
		if (event.key === "Enter") {
			event.preventDefault();
			addTags();
		}
	}
</script>

<div class="flex flex-col gap-2">
	{#if tags.length > 0}
		<div class="flex flex-wrap gap-1.5">
			{#each tags as tag, index (`${tag}-${index}`)}
				<Badge variant="secondary" class="h-auto gap-0.5 py-0.5 pr-0.5">
					<span class="max-w-48 truncate px-1">{tag}</span>
					<Button
						variant="ghost"
						size="icon-xs"
						disabled={disabled}
						aria-label={t("Common.Delete")}
						title={t("Common.Delete")}
						onclick={() => removeTag(index)}
					>
						<XIcon />
					</Button>
				</Badge>
			{/each}
		</div>
	{/if}

	<InputGroup.Root data-disabled={disabled}>
		<InputGroup.Input
			id={inputId}
			bind:value={newTag}
			placeholder={t("Web.Task.Field.AddTag")}
			disabled={disabled}
			aria-invalid={invalid}
			onkeydown={handleKeydown}
		/>
		<InputGroup.Addon align="inline-end">
			<InputGroup.Button
				size="sm"
				disabled={disabled || newTag.trim() === ""}
				onclick={addTags}
			>
				{t("Web.Task.Field.Add")}
			</InputGroup.Button>
		</InputGroup.Addon>
	</InputGroup.Root>
</div>
