<script lang="ts">
	import { Input } from '$lib/components/ui/input';
	import { t, type MessageKey } from '$lib/i18n/index.svelte.js';
	import * as Field from '$lib/components/ui/field';
	let {
		name,
		label,
		value,
		min = 0,
		max = 999,
		disabled = false,
		onchange,
		onError
	}: {
		name: string;
		label: string;
		value: number;
		min?: number;
		max?: number;
		disabled?: boolean;
		onchange: (value: number) => void;
		onError: (name: string, error: MessageKey | null) => void;
	} = $props();
	let invalid = $state(false);
	function edit(input: HTMLInputElement) {
		invalid = !input.validity.valid || !Number.isInteger(input.valueAsNumber);
		onError(name, invalid ? 'Web.Error.TaskReason.InvalidRange' : null);
		if (!invalid) onchange(input.valueAsNumber);
	}
	$effect(() => {
		if (disabled) invalid = false;
		return () => onError(name, null);
	});
</script>

<Field.Field class="w-24 shrink-0" data-invalid={invalid} data-disabled={disabled}>
	{#key disabled}
		<Input
			type="number"
			id={'fight-count-' + name}
			aria-label={label}
			{min}
			{max}
			step={1}
			{value}
			{disabled}
			required
			aria-invalid={invalid}
			oninput={(e: Event) => edit(e.currentTarget as HTMLInputElement)}
		/>
	{/key}
	{#if invalid}<Field.FieldError>{t('Web.Error.TaskReason.InvalidRange')}</Field.FieldError>
	{:else if value > max || value < min}<Field.FieldDescription>
			{t('Web.Fight.Legacy')}
		</Field.FieldDescription>{/if}
</Field.Field>
