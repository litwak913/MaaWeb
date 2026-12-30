<script lang="ts">
	import { untrack } from 'svelte';
	import * as Field from '$lib/components/ui/field/index.js';
	import { Textarea } from '$lib/components/ui/textarea/index.js';
	import { t, type MessageKey } from '$lib/i18n/index.svelte.js';

	let {
		entryType,
		params,
		disabled,
		onchange,
		onDraftError
	}: {
		entryType: string;
		params: Record<string, unknown>;
		disabled: boolean;
		onchange: (params: Record<string, unknown>) => void;
		onDraftError: (error: MessageKey | null) => void;
	} = $props();

	let draft = $state(untrack(() => JSON.stringify(params, null, 2) ?? '{}'));
	let syncedSnapshot = $state(untrack(() => JSON.stringify(params)));
	let parseError = $state<MessageKey | null>(null);

	$effect(() => {
		const snapshot = JSON.stringify(params);
		if (snapshot === untrack(() => syncedSnapshot)) {
			return;
		}
		syncedSnapshot = snapshot;
		draft = JSON.stringify(params, null, 2) ?? '{}';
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
		let parsed: unknown;
		try {
			parsed = JSON.parse(raw);
		} catch {
			parseError = 'Web.Tasks.ParamsJsonInvalid';
			return;
		}
		if (parsed === null || typeof parsed !== 'object' || Array.isArray(parsed)) {
			parseError = 'Web.Tasks.ParamsJsonObject';
			return;
		}
		parseError = null;
		const record = parsed as Record<string, unknown>;
		syncedSnapshot = JSON.stringify(record);
		onchange(record);
	}
</script>

<Field.Field data-invalid={parseError !== null} data-disabled={disabled}>
	<Field.FieldLabel for="task-params-json">
		{t('Web.Tasks.ParamsJsonLabel')}
	</Field.FieldLabel>
	<Textarea
		id="task-params-json"
		value={draft}
		{disabled}
		aria-invalid={parseError !== null}
		rows={14}
		spellcheck={false}
		class="font-mono text-xs"
		data-entry-type={entryType}
		oninput={(event: Event) => handleInput((event.currentTarget as HTMLTextAreaElement).value)}
	/>
	{#if parseError}
		<Field.FieldError>{t(parseError)}</Field.FieldError>
	{:else}
		<Field.FieldDescription>{t('Web.Tasks.ParamsJsonHint')}</Field.FieldDescription>
	{/if}
</Field.Field>
