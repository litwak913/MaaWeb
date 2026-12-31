<script lang="ts">
	import ScanLineIcon from '@lucide/svelte/icons/scan-line';
	import { scans } from '$lib/api/recognition.svelte.js';
	import { tasksSession as tasks } from '$lib/api/tasks.svelte.js';
	import type { RecognitionType } from '$lib/api/types.js';
	import { ws } from '$lib/api/ws.svelte.js';
	import { Button } from '$lib/components/ui/button/index.js';
	import { Spinner } from '$lib/components/ui/spinner/index.js';
	import { t } from '$lib/i18n/index.svelte.js';

	let { type, class: className }: { type: RecognitionType; class?: string } = $props();
	const busy = $derived(
		tasks.running || tasks.linking || tasks.starting || tasks.stopping || tasks.disconnecting
	);
</script>

{#if tasks.toolRun && tasks.toolType === type && busy}
	<Button
		class={className}
		variant="destructive"
		disabled={tasks.stopping || ws.connection !== 'online'}
		onclick={() => void tasks.stop()}
	>
		<Spinner aria-hidden="true" data-icon="inline-start" />
		{t(tasks.linking ? 'Web.Tasks.CancelConnecting' : 'Common.Stop')}
	</Button>
{:else}
	<Button
		class={className}
		disabled={busy || ws.connection !== 'online'}
		onclick={() => {
			scans[type].begin(null);
			void tasks.startRecognition(type);
		}}
	>
		<ScanLineIcon data-icon="inline-start" />
		{t(type === 'Depot' ? 'Depot.Start' : 'Web.Scan.Start')}
	</Button>
{/if}
