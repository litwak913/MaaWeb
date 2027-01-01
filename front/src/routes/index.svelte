<script lang="ts">
	import { blockNavigation } from 'sv-router';
	import * as AlertDialog from '$lib/components/ui/alert-dialog/index.js';
	import QueueList from '$lib/components/tasks/queue-list.svelte';
	import ParamForm from '$lib/components/tasks/param-form.svelte';
	import LogView from '$lib/components/tasks/log-view.svelte';
	import { tasksSession } from '$lib/api/tasks.svelte.js';
	import { appConfig } from '$lib/api/app-config.svelte.js';
	import { t } from '$lib/i18n/index.svelte.js';

	$effect(() => {
		void tasksSession.ensureLoaded();
		void appConfig.ensureLoaded();
	});

	let leaveOpen = $state(false);
	let leaveResolve: ((leave: boolean) => void) | null = null;

	function settleLeave(leave: boolean): void {
		leaveOpen = false;
		const resolve = leaveResolve;
		leaveResolve = null;
		resolve?.(leave);
	}

	function handleLeaveOpenChange(open: boolean): void {
		if (!open) {
			settleLeave(false);
		}
	}

	function confirmLeave(): Promise<boolean> {
		if (!tasksSession.dirty) {
			return Promise.resolve(true);
		}
		if (leaveResolve) {
			return Promise.resolve(false);
		}
		return new Promise<boolean>((resolve) => {
			leaveResolve = resolve;
			leaveOpen = true;
		});
	}

	// dirty 时离开路由提示（可确认放行，不硬卡）
	$effect(() => blockNavigation(() => confirmLeave()));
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

<AlertDialog.Root bind:open={leaveOpen} onOpenChange={handleLeaveOpenChange}>
	<AlertDialog.Content>
		<AlertDialog.Header>
			<AlertDialog.Title>{t('Web.Tasks.Unsaved')}</AlertDialog.Title>
			<AlertDialog.Description>{t('Web.Tasks.UnsavedLeave')}</AlertDialog.Description>
		</AlertDialog.Header>
		<AlertDialog.Footer>
			<AlertDialog.Cancel variant="outline">{t('Common.Cancel')}</AlertDialog.Cancel>
			<AlertDialog.Action variant="destructive" onclick={() => settleLeave(true)}>
				{t('Web.Tasks.Leave')}
			</AlertDialog.Action>
		</AlertDialog.Footer>
	</AlertDialog.Content>
</AlertDialog.Root>
