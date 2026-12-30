<script lang="ts">
	import { tick, untrack } from 'svelte';
	import { Button } from '$lib/components/ui/button/index.js';
	import { Input } from '$lib/components/ui/input/index.js';
	import PlusIcon from '@lucide/svelte/icons/plus';
	import XIcon from '@lucide/svelte/icons/x';
	import { t } from '$lib/i18n/index.svelte.js';

	let {
		value,
		disabled,
		inputId,
		invalid,
		onchange
	}: {
		value: unknown;
		disabled: boolean;
		inputId: string;
		invalid: boolean;
		onchange: (value: unknown) => void;
	} = $props();

	function toStrings(current: unknown): string[] {
		return Array.isArray(current)
			? current.filter((item): item is string => typeof item === 'string')
			: [];
	}

	function cleanThemes(items: readonly string[]): string[] {
		return items.map((item) => item.trim()).filter((item) => item.length > 0);
	}

	function valueKey(items: readonly string[]): string {
		return JSON.stringify(cleanThemes(items));
	}

	let rows = $state<string[]>(untrack(() => toStrings(value)));
	let rowIds = $state<number[]>(untrack(() => rows.map((_, index) => index)));
	let nextRowId = $state(untrack(() => rows.length));
	let syncedKey = $state(untrack(() => valueKey(rows)));
	let listEl: HTMLDivElement | undefined = $state();

	$effect(() => {
		const incoming = toStrings(value);
		const incomingKey = valueKey(incoming);
		if (incomingKey === untrack(() => syncedKey)) {
			return;
		}
		const baseId = untrack(() => nextRowId);
		nextRowId = baseId + incoming.length;
		rows = incoming;
		rowIds = incoming.map((_, index) => baseId + index);
		syncedKey = incomingKey;
	});

	function commit(nextRows: string[], nextIds: number[]): void {
		rows = nextRows;
		rowIds = nextIds;
		const cleaned = cleanThemes(nextRows);
		syncedKey = JSON.stringify(cleaned);
		onchange(cleaned);
	}

	function addRow(): void {
		if (disabled) {
			return;
		}
		commit([...rows, ''], [...rowIds, nextRowId++]);
		void tick().then(() => {
			const inputs = listEl?.querySelectorAll('input');
			if (inputs && inputs.length > 0) {
				inputs[inputs.length - 1]?.focus();
			}
		});
	}

	function removeRow(index: number): void {
		if (disabled) {
			return;
		}
		commit(
			rows.filter((_, current) => current !== index),
			rowIds.filter((_, current) => current !== index)
		);
	}

	function handleInput(index: number, raw: string): void {
		if (disabled) {
			return;
		}
		commit(
			rows.map((item, current) => (current === index ? raw : item)),
			rowIds
		);
	}
</script>

<div class="flex flex-col gap-2" bind:this={listEl}>
	{#each rows as row, index (rowIds[index])}
		<div class="flex items-center gap-1.5">
			<Input
				id={index === 0 ? inputId : `${inputId}-${index}`}
				value={row}
				placeholder={t('TaskQueue.SwitchTheme.Placeholder')}
				{disabled}
				aria-invalid={invalid}
				oninput={(event: Event) =>
					handleInput(index, (event.currentTarget as HTMLInputElement).value)}
			/>
			<Button
				variant="ghost"
				size="icon-sm"
				{disabled}
				aria-label={t('Common.Delete')}
				title={t('Common.Delete')}
				onclick={() => removeRow(index)}
			>
				<XIcon />
			</Button>
		</div>
	{/each}

	<div class="flex items-center justify-center">
		<Button variant="outline" size="sm" {disabled} onclick={addRow}>
			<PlusIcon data-icon="inline-start" />
			{t('TaskQueue.SwitchTheme.Add')}
		</Button>
	</div>
</div>
