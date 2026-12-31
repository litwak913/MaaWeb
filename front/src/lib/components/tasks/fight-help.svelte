<script lang="ts">
	import * as Tooltip from '$lib/components/ui/tooltip';
	import CircleHelp from '@lucide/svelte/icons/circle-help';
	import { t } from '$lib/i18n/index.svelte.js';
	let { text }: { text: string } = $props();
</script>

<Tooltip.Root>
	<Tooltip.Trigger
		type="button"
		aria-label={t('Web.Task.Field.Help')}
		class="shrink-0 text-muted-foreground"
	>
		<CircleHelp class="size-4" />
	</Tooltip.Trigger>
	<Tooltip.Content><span class="whitespace-pre-line">{text}</span></Tooltip.Content>
</Tooltip.Root>
