<script lang="ts">
	import { tick } from 'svelte';
	import { navigate } from 'sv-router/generated';
	import ChevronDownIcon from '@lucide/svelte/icons/chevron-down';
	import ClipboardPasteIcon from '@lucide/svelte/icons/clipboard-paste';
	import FileJsonIcon from '@lucide/svelte/icons/file-json';
	import FolderOpenIcon from '@lucide/svelte/icons/folder-open';
	import PlayIcon from '@lucide/svelte/icons/play';
	import SquareIcon from '@lucide/svelte/icons/square';
	import TriangleAlertIcon from '@lucide/svelte/icons/triangle-alert';
	import { copilotSession as job } from '$lib/api/copilot.svelte.js';
	import { tasksSession as tasks } from '$lib/api/tasks.svelte.js';
	import { ws } from '$lib/api/ws.svelte.js';
	import LogView from '$lib/components/tasks/log-view.svelte';
	import * as Alert from '$lib/components/ui/alert/index.js';
	import { Badge } from '$lib/components/ui/badge/index.js';
	import { Button } from '$lib/components/ui/button/index.js';
	import * as Card from '$lib/components/ui/card/index.js';
	import * as Collapsible from '$lib/components/ui/collapsible/index.js';
	import * as Field from '$lib/components/ui/field/index.js';
	import { Spinner } from '$lib/components/ui/spinner/index.js';
	import { Textarea } from '$lib/components/ui/textarea/index.js';
	import { t, tm, type MessageKey } from '$lib/i18n/index.svelte.js';
	import { formatDuration } from '$lib/tasks/log-format.js';
	import { cn } from '$lib/utils.js';

	let picker: HTMLInputElement;
	let editor = $state<HTMLTextAreaElement | null>(null);
	let dragging = $state(false);
	const preview = $derived(job.draft.preview);
	const run = $derived(tasks.copilotRun);
	const active = $derived(tasks.copilotActive);
	const busy = $derived(tasks.running || tasks.linking || tasks.stopping);
	const online = $derived(ws.connection === 'online');
	const lastRun = $derived(
		!busy && !tasks.starting && !job.uploading && !job.reading && online ? run : null
	);
	const fieldError = $derived(job.inputError ?? job.draft.error);
	const requestError = $derived(job.error ?? (job.uploaded && !busy ? run?.error : null));
	const typeKeys = {
		Copilot: 'Web.Copilot.Regular',
		SSSCopilot: 'TaskQueue.Task.SSSCopilot',
		ParadoxCopilot: 'TaskQueue.Task.ParadoxCopilot'
	} as const;

	const status = $derived.by((): MessageKey => {
		if (job.reading) return 'Web.Copilot.Reading';
		if (job.uploading) return 'Web.Copilot.Uploading';
		if (active && tasks.stopping) return 'Web.Tasks.Stopping';
		if (active && tasks.linking) return 'Connection.Connecting';
		if (active && tasks.running) return 'Web.Log.ChainStatus.running';
		if (job.submitting) return 'Web.Tasks.Starting';
		if (busy || tasks.starting) return 'Web.Copilot.Busy';
		if (!online) return 'Web.Copilot.Offline';
		switch (run?.status) {
			case 'completed':
				return 'Web.Log.ChainStatus.completed';
			case 'stopped':
				return 'Web.Log.ChainStatus.stopped';
			case 'error':
				return 'Web.Log.ChainStatus.error';
			case 'unknown':
				return 'Web.Copilot.UnknownResult';
			default:
				return 'Web.Log.ChainStatus.pending';
		}
	});

	async function pasteClipboard() {
		if (job.locked) return;
		job.reading = true;
		try {
			const text = await navigator.clipboard.readText();
			if (text) {
				job.setDraft(text);
				return;
			}
		} catch {
			// 非安全上下文或浏览器拒绝授权，仍可通过系统粘贴。
		} finally {
			job.reading = false;
		}
		job.rejectInput({ key: 'Web.Copilot.ManualPaste' });
		await tick();
		editor?.focus();
		editor?.select();
	}

	function pasteText(event: ClipboardEvent) {
		const text = event.clipboardData?.getData('text/plain');
		if (
			job.locked ||
			!text ||
			!editor ||
			editor.selectionStart !== 0 ||
			editor.selectionEnd !== editor.value.length
		)
			return;
		event.preventDefault();
		job.setDraft(text);
	}

	function dragOver(event: DragEvent) {
		if (!event.dataTransfer?.types.includes('Files')) return;
		event.preventDefault();
		event.dataTransfer.dropEffect = job.locked ? 'none' : 'copy';
		dragging = !job.locked;
	}

	function drop(event: DragEvent) {
		if (!event.dataTransfer?.types.includes('Files')) return;
		event.preventDefault();
		dragging = false;
		void job.importFiles(event.dataTransfer.files);
	}
</script>

<svelte:window
	ondragover={dragOver}
	ondragleave={(event: DragEvent) => {
		if (!event.relatedTarget) dragging = false;
	}}
	ondrop={drop}
	ondragend={() => (dragging = false)}
/>

<div
	class="grid min-w-0 grid-cols-1 gap-4 p-4 lg:h-[calc(100svh-3rem)] lg:grid-cols-[minmax(0,40%)_minmax(0,1fr)] lg:overflow-hidden"
>
	<Card.Root class={cn('min-h-0 min-w-0', dragging && 'ring-2 ring-primary')}>
		<Card.Header>
			<Card.Title>{t('Copilot.Title')}</Card.Title>
			<Card.Description>{t('Web.Copilot.Hint')}</Card.Description>
		</Card.Header>
		<Card.Content class="flex min-h-0 flex-1 flex-col gap-4 overflow-y-auto pb-1">
			<input
				type="file"
				accept=".json"
				hidden
				bind:this={picker}
				onchange={() => {
					if (picker.files) void job.importFiles(picker.files);
					picker.value = '';
				}}
			/>
			<div class="flex flex-wrap items-center gap-2">
				<Button variant="outline" onclick={() => picker.click()} disabled={job.locked}>
					<FolderOpenIcon data-icon="inline-start" />{t('Web.Copilot.ChooseFile')}
				</Button>
				<Button variant="outline" onclick={pasteClipboard} disabled={job.locked}>
					<ClipboardPasteIcon data-icon="inline-start" />{t('Web.Copilot.Paste')}
				</Button>
				<Button
					variant="ghost"
					class="ml-auto"
					onclick={() => job.setDraft('')}
					disabled={job.locked || (!job.content && !job.error && !job.inputError)}
				>
					{t('Common.Clear')}
				</Button>
			</div>

			{#if requestError && !tasks.connectionRequired && !fieldError}
				<Alert.Root variant="destructive">
					<TriangleAlertIcon />
					<Alert.Description class="wrap-anywhere">{tm(requestError)}</Alert.Description>
				</Alert.Root>
			{/if}
			{#if tasks.connectionRequired}
				<Alert.Root>
					<TriangleAlertIcon />
					<Alert.Title>{t('Web.Tasks.ConnectionRequiredTitle')}</Alert.Title>
					<Alert.Description>
						{t('Web.Tasks.ConnectionRequiredDescription')}
						<Button
							variant="outline"
							size="sm"
							onclick={() => {
								tasks.dismissConnectionRequired();
								void navigate('/settings/connection');
							}}
						>
							{t('Web.Tasks.GoToConnection')}
						</Button>
					</Alert.Description>
				</Alert.Root>
			{/if}

			{#if preview}
				<Card.Root size="sm" class="shrink-0">
					<Card.Header>
						<Card.Title class="wrap-anywhere">
							{job.uploaded?.stage_name ?? preview.stage}
						</Card.Title>
						<Card.Description class="wrap-anywhere">
							{job.filename || t('Web.Copilot.Pasted')}
						</Card.Description>
					</Card.Header>
					<Card.Content class="flex flex-col gap-2">
						<div class="flex flex-wrap gap-2">
							<Badge variant="secondary">
								{t(typeKeys[job.uploaded?.task_type ?? preview.type])}
							</Badge>
							<Badge variant="outline">
								{t(job.uploaded ? 'Web.Copilot.Validated' : 'Web.Copilot.Unvalidated')}
							</Badge>
						</div>
						{#if preview.title}<p class="font-medium wrap-anywhere">{preview.title}</p>{/if}
						{#if preview.details && preview.details !== preview.title}<p
								class="max-h-40 overflow-y-auto wrap-anywhere whitespace-pre-wrap text-muted-foreground"
							>
								{preview.details}
							</p>{/if}
					</Card.Content>
				</Card.Root>
			{/if}

			<Collapsible.Root bind:open={job.expanded} class="flex flex-col gap-2">
				{#if preview && !fieldError}
					<Collapsible.Trigger>
						{#snippet child({ props })}
							<Button {...props} variant="ghost" class="w-full justify-start">
								<FileJsonIcon data-icon="inline-start" />{t('Web.Copilot.Editor')}
								<ChevronDownIcon
									data-icon="inline-end"
									class={cn('ml-auto', job.expanded && 'rotate-180')}
								/>
							</Button>
						{/snippet}
					</Collapsible.Trigger>
				{/if}
				<Collapsible.Content>
					<Field.Group>
						<Field.Field data-invalid={!!fieldError} data-disabled={job.locked}>
							<Field.Label class={cn(preview && !fieldError && 'sr-only')} for="copilot-json">
								{t('Web.Copilot.Editor')}
							</Field.Label>
							{#if fieldError}
								<Field.Error id="copilot-error">{tm(fieldError)}</Field.Error>
							{/if}
							<Textarea
								id="copilot-json"
								bind:ref={editor}
								value={job.content}
								class="field-sizing-fixed h-52 min-h-32 lg:h-[32svh]"
								placeholder={t('Web.Copilot.PlaceholderText')}
								spellcheck={false}
								disabled={job.locked}
								aria-invalid={!!fieldError}
								aria-describedby={fieldError ? 'copilot-error' : undefined}
								onpaste={pasteText}
								oninput={(event: Event & { currentTarget: HTMLTextAreaElement }) =>
									job.setDraft(event.currentTarget.value, job.filename, true)}
							/>
						</Field.Field>
					</Field.Group>
				</Collapsible.Content>
			</Collapsible.Root>
		</Card.Content>

		<Card.Footer class="flex flex-col gap-3">
			<div class="flex w-full flex-wrap items-center justify-between gap-2" role="status">
				<span class="text-muted-foreground">
					{t(lastRun ? 'Web.Copilot.LastRun' : 'Web.Copilot.Status')}
				</span>
				<span>
					{t(status)}
					{#if lastRun?.duration !== undefined}
						· {formatDuration(lastRun.duration)}
					{/if}
				</span>
			</div>
			{#if active && busy}
				<Button
					variant="destructive"
					class="w-full"
					size="lg"
					disabled={tasks.stopping}
					onclick={() => void tasks.stop()}
				>
					{#if tasks.stopping}
						<Spinner data-icon="inline-start" />{t('Web.Tasks.Stopping')}
					{:else}
						<SquareIcon data-icon="inline-start" />{t(
							tasks.linking ? 'Web.Tasks.CancelConnecting' : 'Common.Stop'
						)}
					{/if}
				</Button>
			{:else}
				<Button
					class="w-full"
					size="lg"
					disabled={!job.canStart || !online}
					onclick={() => void job.start()}
				>
					{#if job.uploading || job.submitting}
						<Spinner data-icon="inline-start" />{t(
							job.uploading ? 'Web.Copilot.Uploading' : 'Web.Tasks.Starting'
						)}
					{:else}
						<PlayIcon data-icon="inline-start" />{t('Copilot.Start')}
					{/if}
				</Button>
			{/if}
		</Card.Footer>
	</Card.Root>
	<div class="h-[60svh] min-h-0 min-w-0 lg:h-full">
		<LogView scope="copilot" />
	</div>
</div>
