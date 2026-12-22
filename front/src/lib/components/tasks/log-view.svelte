<script lang="ts">
	import * as Card from "$lib/components/ui/card/index.js";
	import * as Empty from "$lib/components/ui/empty/index.js";
	import { t } from "$lib/i18n/index.svelte.js";
</script>

<Card.Root class="flex h-full min-h-0 flex-col">
	<Card.Header>
		<Card.Title>{t("Web.Tasks.LogTitle")}</Card.Title>
	</Card.Header>
	<Card.Content class="min-h-0 flex-1 overflow-y-auto">
		<Empty.Root>
			<Empty.Header>
				<Empty.Description>{t("Web.Tasks.LogPlaceholder")}</Empty.Description>
			</Empty.Header>
		</Empty.Root>
	</Card.Content>
</Card.Root>
