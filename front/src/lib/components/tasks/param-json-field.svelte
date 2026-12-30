<script lang="ts">
	import { untrack } from 'svelte';
	import { Textarea } from '$lib/components/ui/textarea/index.js';
	import type { FieldDescriptor } from '$lib/api/types.js';
	import type { MessageKey } from '$lib/i18n/index.svelte.js';

	let {
		field,
		value,
		disabled,
		inputId,
		invalid,
		onchange,
		onDraftError
	}: {
		field: FieldDescriptor;
		value: unknown;
		disabled: boolean;
		inputId: string;
		invalid: boolean;
		onchange: (value: unknown) => void;
		onDraftError: (error: MessageKey | null) => void;
	} = $props();

	function formatValue(current: unknown): string {
		if (current === undefined) {
			return '';
		}
		return JSON.stringify(current, null, 2) ?? '';
	}

	function valueKey(current: unknown): string {
		if (current === undefined) {
			return '__undefined__';
		}
		return JSON.stringify(current) ?? `__${typeof current}__`;
	}

	let draft = $state(untrack(() => formatValue(value)));
	let syncedKey = $state(untrack(() => valueKey(value)));
	let parseError = $state<MessageKey | null>(null);

	$effect(() => {
		const incomingKey = valueKey(value);
		if (incomingKey === untrack(() => syncedKey)) {
			return;
		}
		syncedKey = incomingKey;
		draft = formatValue(value);
		parseError = null;
	});

	$effect(() => {
		onDraftError(parseError);
	});

	$effect(() => () => onDraftError(null));

	function handleInput(raw: string): void {
		draft = raw;
		if (disabled) {
			return;
		}
		if (raw.trim() === '') {
			parseError = null;
			syncedKey = valueKey(undefined);
			onchange(undefined);
			return;
		}
		let parsed: unknown;
		try {
			parsed = JSON.parse(raw);
		} catch {
			parseError = 'Web.Tasks.ParamsJsonInvalid';
			return;
		}
		parseError = null;
		syncedKey = valueKey(parsed);
		onchange(parsed);
	}

	const placeholder = $derived(
		field.default !== undefined ? JSON.stringify(field.default) : undefined
	);
</script>

<Textarea
	id={inputId}
	value={draft}
	{placeholder}
	{disabled}
	aria-invalid={invalid || parseError !== null}
	rows={4}
	spellcheck={false}
	class="font-mono text-xs"
	oninput={(event: Event) => handleInput((event.currentTarget as HTMLTextAreaElement).value)}
/>
