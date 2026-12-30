<script lang="ts">
	import * as Card from '$lib/components/ui/card/index.js';
	import { t } from '$lib/i18n/index.svelte.js';
</script>

<Card.Root>
	<Card.Header>
		<Card.Title>{t('Settings.Advanced.Title')}</Card.Title>
		<Card.Description>{t('Web.Settings.Advanced.Description')}</Card.Description>
	</Card.Header>
	<Card.Content>
		<p class="text-sm text-muted-foreground">
			{t('Web.Settings.Advanced.Body')}
		</p>
	</Card.Content>
</Card.Root>
