<script lang="ts">
	import RecognitionPanel from '$lib/components/debug/recognition-panel.svelte';
	import EventPanel from '$lib/components/debug/event-panel.svelte';
	import ItemPanel from '$lib/components/debug/item-panel.svelte';
	import OperatorPanel from '$lib/components/debug/operator-panel.svelte';
	import * as Tabs from '$lib/components/ui/tabs/index.js';
	import { t } from '$lib/i18n/index.svelte.js';

	let tab = $state('events');
</script>

<Tabs.Root bind:value={tab} class="min-w-0 gap-4 p-4">
	<Tabs.List class="max-w-full justify-start overflow-x-auto">
		<Tabs.Trigger value="events">{t('Web.Debug.Title')}</Tabs.Trigger>
		<Tabs.Trigger value="recruit">{t('Recruit.Recognition.Title')}</Tabs.Trigger>
		<Tabs.Trigger value="operators">{t('Web.Operators.Title')}</Tabs.Trigger>
		<Tabs.Trigger value="items">{t('Web.Items.Title')}</Tabs.Trigger>
	</Tabs.List>
	<Tabs.Content value="events">
		<EventPanel />
	</Tabs.Content>
	<Tabs.Content value="recruit">
		{#if tab === 'recruit'}<RecognitionPanel type="Recruit" />{/if}
	</Tabs.Content>
	<Tabs.Content value="operators">
		{#if tab === 'operators'}
			<OperatorPanel />
		{/if}
	</Tabs.Content>
	<Tabs.Content value="items">
		{#if tab === 'items'}
			<ItemPanel />
		{/if}
	</Tabs.Content>
</Tabs.Root>
