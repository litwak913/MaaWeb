<script lang="ts">
	import { toast } from 'svelte-sonner';
	import { Button } from '$lib/components/ui/button/index.js';
	import * as Dialog from '$lib/components/ui/dialog/index.js';
	import * as Field from '$lib/components/ui/field/index.js';
	import { Input } from '$lib/components/ui/input/index.js';
	import { Spinner } from '$lib/components/ui/spinner/index.js';
	import { Textarea } from '$lib/components/ui/textarea/index.js';
	import { apiErrorToMessage } from '$lib/api/error-message.js';
	import { infrastPlans } from '$lib/api/infrast-plans.svelte.js';
	import type { InfrastPlanSummary } from '$lib/api/types.js';
	import { t, tm, type Message } from '$lib/i18n/index.svelte.js';

	const MAX_BYTES = 1024 * 1024;

	let {
		open = $bindable(false),
		onimported
	}: {
		open?: boolean;
		onimported: (summary: InfrastPlanSummary) => void;
	} = $props();

	let filename = $state('');
	let content = $state('');
	let error = $state<Message | null>(null);

	async function handleFile(event: Event): Promise<void> {
		const input = event.currentTarget as HTMLInputElement;
		const file = input.files?.[0];
		if (!file) return;
		if (file.size > MAX_BYTES) {
			error = { key: 'Web.Error.InfrastPlanTooLarge' };
			return;
		}
		filename = file.name;
		content = await file.text();
		error = null;
	}

	async function submit(): Promise<void> {
		if (infrastPlans.importing) return;
		if (!content.trim()) {
			error = { key: 'Web.Infrast.ImportEmpty' };
			return;
		}
		error = null;
		try {
			// 粘贴内容没有文件名时沿用 Copilot 上传的 paste.json 约定。
			const summary = await infrastPlans.importPlan(filename.trim() || 'paste.json', content);
			toast.success(t('Web.Infrast.ImportSuccess'));
			onimported(summary);
			open = false;
			filename = '';
			content = '';
		} catch (cause) {
			error = apiErrorToMessage(cause);
		}
	}
</script>

<Dialog.Root bind:open>
	<Dialog.Content class="sm:max-w-lg">
		<Dialog.Header>
			<Dialog.Title>{t('Web.Infrast.ImportTitle')}</Dialog.Title>
			<Dialog.Description>{t('Web.Infrast.ImportHint')}</Dialog.Description>
		</Dialog.Header>
		<Field.FieldGroup>
			<Field.Field>
				<Field.FieldLabel for="infrast-import-file">{t('Web.Infrast.ImportFile')}</Field.FieldLabel>
				<Input
					id="infrast-import-file"
					type="file"
					accept=".json,application/json"
					onchange={handleFile}
				/>
				{#if filename}
					<Field.FieldDescription>{filename}</Field.FieldDescription>
				{/if}
			</Field.Field>
			<Field.Field data-invalid={error !== null}>
				<Field.FieldLabel for="infrast-import-content">
					{t('Web.Infrast.ImportPaste')}
				</Field.FieldLabel>
				<Textarea
					id="infrast-import-content"
					bind:value={content}
					rows={10}
					placeholder={t('Web.Infrast.ImportPlaceholder')}
					aria-invalid={error !== null}
				/>
				{#if error}
					<Field.FieldError>{tm(error)}</Field.FieldError>
				{/if}
			</Field.Field>
		</Field.FieldGroup>
		<Dialog.Footer>
			<Dialog.Close>
				{#snippet child({ props })}
					<Button variant="outline" {...props}>{t('Common.Cancel')}</Button>
				{/snippet}
			</Dialog.Close>
			<Button onclick={submit} disabled={infrastPlans.importing}>
				{#if infrastPlans.importing}
					<Spinner data-icon="inline-start" />
				{/if}
				{t('Web.Infrast.ImportSubmit')}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
