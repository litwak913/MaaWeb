<script lang="ts">
	import { toast } from 'svelte-sonner';
	import CopyIcon from '@lucide/svelte/icons/copy';
	import DownloadIcon from '@lucide/svelte/icons/download';
	import { Button } from '$lib/components/ui/button/index.js';
	import * as Dialog from '$lib/components/ui/dialog/index.js';
	import * as Field from '$lib/components/ui/field/index.js';
	import * as Select from '$lib/components/ui/select/index.js';
	import { Textarea } from '$lib/components/ui/textarea/index.js';
	import { t } from '$lib/i18n/index.svelte.js';
	import { exportDepot, type DepotFormat, type DepotRow } from '$lib/tools/depot.js';

	let { rows }: { rows: DepotRow[] } = $props();
	const formats = $derived<{ value: DepotFormat; label: string }[]>([
		{ value: 'arkplanner', label: t('Depot.Export.Arkplanner') },
		{ value: 'lolicon', label: t('Depot.Export.Lolicon') },
		{ value: 'md', label: t('Depot.Export.Markdown') },
		{ value: 'csv', label: t('Depot.Export.Csv') }
	]);
	let format = $state<DepotFormat>('arkplanner');
	let manualCopy = $state('');
	let textarea = $state<HTMLTextAreaElement | null>(null);

	async function runExport() {
		if (!rows.length) return;
		const content = exportDepot(rows, format);
		if (format === 'csv' || format === 'md') {
			const mime = format === 'csv' ? 'text/csv' : 'text/markdown';
			const url = URL.createObjectURL(new Blob([content], { type: `${mime};charset=utf-8` }));
			const link = document.createElement('a');
			link.href = url;
			link.download = `Arknights_Depot_Export.${format}`;
			link.click();
			setTimeout(() => URL.revokeObjectURL(url), 1000);
			return;
		}
		try {
			await navigator.clipboard.writeText(content);
			toast.success(t('Recognition.CopiedToClipboard'), { position: 'top-center' });
		} catch {
			// 局域网 HTTP 或 WebView 可能没有 Clipboard API。
			manualCopy = content;
		}
	}
</script>

<Field.Group class="w-48 gap-1.5">
	<Field.Field>
		<Select.Root type="single" items={formats} bind:value={format} allowDeselect={false}>
			<Select.Trigger class="w-full" aria-label={t('Recognition.ExportTo')}>
				<Select.Value />
			</Select.Trigger>
			<Select.Content>
				<Select.Group>
					{#each formats as option (option.value)}
						<Select.Item {...option}>{option.label}</Select.Item>
					{/each}
				</Select.Group>
			</Select.Content>
		</Select.Root>
	</Field.Field>
	<Button variant="outline" disabled={!rows.length} onclick={runExport}>
		{#if format === 'md' || format === 'csv'}
			<DownloadIcon data-icon="inline-start" />
		{:else}
			<CopyIcon data-icon="inline-start" />
		{/if}
		{t('Recognition.Export')}
	</Button>
</Field.Group>

<Dialog.Root
	open={!!manualCopy}
	onOpenChange={(open) => {
		if (!open) manualCopy = '';
	}}
>
	<Dialog.Content>
		<Dialog.Header>
			<Dialog.Title>{t('Recognition.Export')}</Dialog.Title>
			<Dialog.Description>{t('Web.Depot.ManualCopy')}</Dialog.Description>
		</Dialog.Header>
		<Textarea
			bind:ref={textarea}
			aria-label={t('Recognition.Export')}
			readonly
			value={manualCopy}
			class="h-48 resize-none"
		/>
		<Dialog.Footer>
			<Button
				onclick={() => {
					textarea?.focus();
					textarea?.select();
				}}
			>
				{t('TaskQueue.SelectAll')}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
