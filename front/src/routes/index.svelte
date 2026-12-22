<script lang="ts">
	import { blockNavigation } from "sv-router";
	import QueueList from "$lib/components/tasks/queue-list.svelte";
	import ParamForm from "$lib/components/tasks/param-form.svelte";
	import LogView from "$lib/components/tasks/log-view.svelte";
	import { tasksSession } from "$lib/api/tasks.svelte.js";
	import { t } from "$lib/i18n/index.svelte.js";

	$effect(() => {
		void tasksSession.ensureLoaded();
	});

	// Q3 可选强化：dirty 时离开路由提示（可确认放行，不硬卡）
	$effect(() =>
		blockNavigation(() => {
			if (!tasksSession.dirty) {
				return true;
			}
			return window.confirm(t("Web.Tasks.UnsavedLeave"));
		}),
	);
</script>

<div
	class="grid min-w-0 grid-cols-1 gap-4 p-4 lg:h-[calc(100svh-3rem)] lg:grid-cols-[280px_minmax(0,1fr)_minmax(0,40%)] lg:overflow-hidden"
>
	<div class="min-h-0 min-w-0">
		<QueueList />
	</div>
	<div class="min-h-0 min-w-0">
		<ParamForm />
	</div>
	<div class="min-h-0 min-w-0">
		<LogView />
	</div>
</div>
