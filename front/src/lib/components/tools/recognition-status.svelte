<script lang="ts">
	import { navigate } from 'sv-router/generated';
	import { apiCodeToMessage } from '$lib/api/error-message.js';
	import { scans } from '$lib/api/recognition.svelte.js';
	import { tasksSession as tasks } from '$lib/api/tasks.svelte.js';
	import type { RecognitionType } from '$lib/api/types.js';
	import * as Alert from '$lib/components/ui/alert/index.js';
	import { Button } from '$lib/components/ui/button/index.js';
	import { t, tm } from '$lib/i18n/index.svelte.js';

	let { type }: { type: RecognitionType } = $props();
	const scan = $derived(scans[type]);
	const event = $derived(scan.event);
	const active = $derived(tasks.toolRun && tasks.toolType === type);
</script>

{#if tasks.connectionRequired}
	<Button variant="outline" onclick={() => navigate('/settings/connection')}>
		{t('Web.Peep.GoConnection')}
	</Button>
{/if}
{#if scan.error || event?.state === 'failed'}
	<Alert.Root variant="destructive">
		<Alert.Description>
			{tm(scan.error ?? apiCodeToMessage(event?.code ?? `${scan.name}_failed`))}
		</Alert.Description>
	</Alert.Root>
{:else if event || (active && (tasks.linking || tasks.running))}
	<span class="text-sm text-muted-foreground" role="status">
		{#if active && tasks.linking}
			{t('Web.Tasks.Status.Connecting')}
		{:else if event?.state === 'progress'}
			{t(type === 'Depot' ? 'Web.Items.Progress' : 'Web.Scan.Progress', { count: event.count })}
		{:else if event?.state === 'stopped'}
			{t('Web.Log.ChainStatus.stopped')}
		{:else if event?.state === 'saved'}
			{t(type === 'Depot' ? 'Web.Items.Saved' : 'Web.Scan.Saved')}
		{:else}
			{t('Web.Tasks.Status.Running')}
		{/if}
	</span>
{/if}
