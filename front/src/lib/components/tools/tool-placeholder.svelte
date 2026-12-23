<script lang="ts">
	import * as Empty from "$lib/components/ui/empty/index.js";
	import ConstructionIcon from "@lucide/svelte/icons/construction";
	import { t, type MessageKey } from "$lib/i18n/index.svelte.js";

	let { labelKey }: { labelKey: MessageKey } = $props();
</script>

<div class="flex min-h-72 flex-1 items-center justify-center rounded-xl border border-dashed">
	<Empty.Root class="flex-none border-0">
		<Empty.Header>
			<Empty.Media variant="icon">
				<ConstructionIcon />
			</Empty.Media>
			<Empty.Title>{t(labelKey)}</Empty.Title>
			<Empty.Description>{t("Web.Tools.ComingSoon")}</Empty.Description>
		</Empty.Header>
	</Empty.Root>
</div>
