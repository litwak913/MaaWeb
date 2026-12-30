<script lang="ts">
	import { untrack } from 'svelte';
	import { Input } from '$lib/components/ui/input/index.js';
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
		if (typeof current === 'number' && Number.isFinite(current)) {
			return String(current);
		}
		if (current === undefined) {
			return '';
		}
		return JSON.stringify(current) ?? '';
	}

	function valueKey(current: unknown): string {
		if (current === undefined) {
			return '__undefined__';
		}
		return JSON.stringify(current) ?? `__${typeof current}__`;
	}

	let draft = $state(untrack(() => formatValue(value)));
	let syncedKey = $state(untrack(() => valueKey(value)));
	let draftError = $state<MessageKey | null>(null);

	$effect(() => {
		const incomingKey = valueKey(value);
		if (incomingKey === untrack(() => syncedKey)) {
			return;
		}
		syncedKey = incomingKey;
		draft = formatValue(value);
		draftError = null;
	});

	$effect(() => {
		onDraftError(draftError);
	});

	$effect(() => () => onDraftError(null));

	function parseDraft(
		raw: string
	): { ok: true; value: number | undefined } | { ok: false; error: MessageKey } {
		const trimmed = raw.trim();
		if (trimmed === '') {
			if (field.required) {
				return { ok: false, error: 'Web.Error.TaskReason.MissingField' };
			}
			return { ok: true, value: undefined };
		}
		const parsed = Number(trimmed);
		if (!Number.isFinite(parsed)) {
			return { ok: false, error: 'Web.Error.TaskReason.InvalidType' };
		}
		if (field.kind === 'int' && !Number.isInteger(parsed)) {
			return { ok: false, error: 'Web.Error.TaskReason.InvalidType' };
		}
		if (
			(field.min !== undefined && parsed < field.min) ||
			(field.max !== undefined && parsed > field.max)
		) {
			return { ok: false, error: 'Web.Error.TaskReason.InvalidRange' };
		}
		return { ok: true, value: parsed };
	}

	function handleInput(raw: string): void {
		draft = raw;
		if (disabled) {
			return;
		}
		const result = parseDraft(raw);
		if (!result.ok) {
			draftError = result.error;
			if (result.error === 'Web.Error.TaskReason.MissingField') {
				syncedKey = valueKey(undefined);
				onchange(undefined);
			}
			return;
		}
		draftError = null;
		const next = result.value;
		syncedKey = valueKey(next);
		onchange(next);
	}

	function handleBlur(): void {
		if (disabled || draftError !== null) {
			return;
		}
		const result = parseDraft(draft);
		if (result.ok) {
			draft = formatValue(result.value);
		}
	}
</script>

<Input
	id={inputId}
	type="number"
	value={draft}
	min={field.min}
	max={field.max}
	step={field.kind === 'int' ? 1 : 'any'}
	placeholder={field.default !== undefined ? formatValue(field.default) : undefined}
	{disabled}
	aria-invalid={invalid || draftError !== null}
	oninput={(event: Event) => handleInput((event.currentTarget as HTMLInputElement).value)}
	onblur={handleBlur}
/>
