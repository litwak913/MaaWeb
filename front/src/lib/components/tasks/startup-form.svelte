<script lang="ts">
	import { onMount } from 'svelte';
	import { Checkbox } from '$lib/components/ui/checkbox/index.js';
	import * as Field from '$lib/components/ui/field/index.js';
	import { Input } from '$lib/components/ui/input/index.js';
	import { Switch } from '$lib/components/ui/switch/index.js';
	import { appConfig } from '$lib/api/app-config.svelte.js';
	import { tasksSession } from '$lib/api/tasks.svelte.js';
	import type { TaskEntry } from '$lib/api/types.js';
	import { t, type MessageKey } from '$lib/i18n/index.svelte.js';
	import ParamHelp from './param-help.svelte';

	let {
		entryIndex,
		entry,
		running,
		runtimeLocked,
		issues
	}: {
		entryIndex: number;
		entry: TaskEntry;
		running: boolean;
		runtimeLocked: boolean;
		issues: ReadonlyMap<string, MessageKey>;
	} = $props();

	const descriptor = $derived(tasksSession.descriptorFor('StartUp'));
	const accountField = $derived(descriptor?.fields.find((field) => field.name === 'account_name'));
	const startGameField = $derived(
		descriptor?.fields.find((field) => field.name === 'start_game_enabled')
	);
	const accountDisabled = $derived(
		runtimeLocked || (running && !accountField?.runtime_editable)
	);
	const startGameDisabled = $derived(
		runtimeLocked || (running && !startGameField?.runtime_editable)
	);
	const switchDisabled = $derived(runtimeLocked || running);

	const accountName = $derived(
		typeof entry.params.account_name === 'string' ? entry.params.account_name : ''
	);
	const explicitSwitch = $derived(entry.gui?.startup?.account_switch_enabled);
	// 旧配置缺失开关字段时按账号名是否非空迁移为开启（对齐 WPF 反序列化）。
	const switchEnabled = $derived(
		typeof explicitSwitch === 'boolean' ? explicitSwitch : accountName.trim().length > 0
	);
	const startGameEnabled = $derived(
		typeof entry.params.start_game_enabled === 'boolean'
			? entry.params.start_game_enabled
			: Boolean(startGameField?.default)
	);
	const accountError = $derived(issues.get('account_name') ?? null);
	const startGameError = $derived(issues.get('start_game_enabled') ?? null);
	const canSwitchAccount = $derived(appConfig.accountSwitchSupported);
	const showStartGame = $derived(!appConfig.isPcConnection);
	const switchId = $derived(`task-field-${entryIndex}-StartUp-account-switch`);
	const accountId = $derived(`task-field-${entryIndex}-StartUp-account_name`);
	const startGameId = $derived(`task-field-${entryIndex}-StartUp-start_game_enabled`);

	onMount(() => {
		const refresh = () => {
			void appConfig.refresh();
		};
		refresh();
		window.addEventListener('focus', refresh);
		return () => window.removeEventListener('focus', refresh);
	});

	function setSwitch(enabled: boolean): void {
		tasksSession.setStartupAccountSwitch(entryIndex, enabled);
	}

	function setAccountName(value: string): void {
		tasksSession.setParam(entryIndex, 'account_name', value);
	}

	function handleAccountInput(event: Event): void {
		setAccountName((event.currentTarget as HTMLInputElement).value);
	}

	function handleAccountBlur(): void {
		const trimmed = accountName.trim();
		if (trimmed !== accountName) {
			setAccountName(trimmed);
		}
	}

	function setStartGame(enabled: boolean): void {
		tasksSession.setParam(entryIndex, 'start_game_enabled', enabled);
	}
</script>

<Field.FieldGroup class="gap-4">
	{#if !appConfig.loaded}
		<Field.FieldDescription>{t('Web.Tasks.Loading')}</Field.FieldDescription>
	{:else if !canSwitchAccount && !showStartGame}
		<Field.FieldDescription>{t('Web.Startup.PcModeHint')}</Field.FieldDescription>
	{:else}
		{#if canSwitchAccount}
			<Field.Field>
				<div class="flex min-w-0 flex-wrap items-center gap-2">
					<Checkbox
						id={switchId}
						checked={switchEnabled}
						disabled={switchDisabled}
						onCheckedChange={(checked) => setSwitch(checked === true)}
					/>
					<Field.FieldLabel for={switchId}>{t('Connection.AccountSwitch')}</Field.FieldLabel>
					<ParamHelp text={t('Connection.AccountSwitch.Tip')} />
				</div>
			</Field.Field>
			{#if switchEnabled}
				<Field.Field data-invalid={accountError !== null} data-disabled={accountDisabled}>
					<Field.FieldLabel for={accountId}>{t('Web.Task.Field.AccountName')}</Field.FieldLabel>
					<Input
						id={accountId}
						value={accountName}
						disabled={accountDisabled}
						aria-invalid={accountError !== null}
						oninput={handleAccountInput}
						onblur={handleAccountBlur}
					/>
					{#if accountError}
						<Field.FieldError>{t(accountError)}</Field.FieldError>
					{/if}
				</Field.Field>
			{/if}
		{/if}
		{#if showStartGame}
			<Field.Field
				data-invalid={startGameError !== null}
				data-disabled={startGameDisabled}
			>
				<div class="flex items-center justify-between gap-2">
					<Field.FieldLabel for={startGameId}>{t('Connection.LaunchClient')}</Field.FieldLabel>
					<Switch
						id={startGameId}
						checked={startGameEnabled}
						disabled={startGameDisabled}
						aria-invalid={startGameError !== null}
						onCheckedChange={(checked) => setStartGame(checked === true)}
					/>
				</div>
				{#if startGameError}
					<Field.FieldError>{t(startGameError)}</Field.FieldError>
				{/if}
			</Field.Field>
		{/if}
	{/if}
</Field.FieldGroup>
