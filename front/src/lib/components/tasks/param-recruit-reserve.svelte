<script lang="ts">
	import MinusIcon from '@lucide/svelte/icons/minus';
	import PlusIcon from '@lucide/svelte/icons/plus';
	import * as InputGroup from '$lib/components/ui/input-group/index.js';
	import { t, type MessageKey } from '$lib/i18n/index.svelte.js';

	let {
		value,
		disabled,
		invalid,
		onchange,
		onDraftError
	}: {
		value: number;
		disabled: boolean;
		invalid: boolean;
		onchange: (next: number) => void;
		onDraftError: (error: MessageKey | null) => void;
	} = $props();
	let draft = $derived(value);
	const valid = $derived(Number.isInteger(draft) && draft >= 1 && draft <= 999);

	$effect(() => {
		onDraftError(valid || disabled ? null : 'Web.Recruit.ReserveRange');
	});
	$effect(() => () => onDraftError(null));

	function update(next: number): void {
		draft = next;
		if (valid && !disabled) onchange(draft);
	}
</script>

<InputGroup.Root class="max-w-40">
	<InputGroup.Addon>
		<InputGroup.Button
			size="icon-xs"
			aria-label={t('Web.Recruit.Decrease')}
			disabled={disabled || value <= 1}
			onclick={() => update(value - 1)}
		>
			<MinusIcon />
		</InputGroup.Button>
	</InputGroup.Addon>
	<InputGroup.Input
		type="number"
		min={1}
		max={999}
		step={1}
		value={draft}
		{disabled}
		aria-label={t('Recruit.Level3PermitReserve')}
		aria-invalid={invalid || !valid}
		oninput={(e: Event) => update((e.currentTarget as HTMLInputElement).valueAsNumber)}
	/>
	<InputGroup.Addon align="inline-end">
		<InputGroup.Button
			size="icon-xs"
			aria-label={t('Web.Recruit.Increase')}
			disabled={disabled || value >= 999}
			onclick={() => update(value + 1)}
		>
			<PlusIcon />
		</InputGroup.Button>
	</InputGroup.Addon>
</InputGroup.Root>
