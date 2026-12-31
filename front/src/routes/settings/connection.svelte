<script lang="ts">
	import * as AlertDialog from '$lib/components/ui/alert-dialog/index.js';
	import { Checkbox } from '$lib/components/ui/checkbox/index.js';
	import {
		CONFIGS,
		ADVANCED,
		configLabel,
		normalizeAddress,
		type ConnectConfig,
		type TouchMode
	} from '$lib/api/connection-settings.js';
	import * as Alert from '$lib/components/ui/alert/index.js';
	import * as Card from '$lib/components/ui/card/index.js';
	import * as Collapsible from '$lib/components/ui/collapsible/index.js';
	import * as Field from '$lib/components/ui/field/index.js';
	import * as Select from '$lib/components/ui/select/index.js';
	import { Badge } from '$lib/components/ui/badge/index.js';
	import { Button } from '$lib/components/ui/button/index.js';
	import { Spinner } from '$lib/components/ui/spinner/index.js';
	import { Input } from '$lib/components/ui/input/index.js';
	import { Textarea } from '$lib/components/ui/textarea/index.js';
	import TriangleAlertIcon from '@lucide/svelte/icons/triangle-alert';
	import XIcon from '@lucide/svelte/icons/x';
	import ChevronDownIcon from '@lucide/svelte/icons/chevron-down';
	import CircleCheckIcon from '@lucide/svelte/icons/circle-check';
	import CircleXIcon from '@lucide/svelte/icons/circle-x';
	import CircleHelpIcon from '@lucide/svelte/icons/circle-help';
	import { getStatus } from '$lib/api/status.svelte.js';
	import { connectSession } from '$lib/api/connect.svelte.js';
	import { formatClock, t, tm, type MessageKey } from '$lib/i18n/index.svelte.js';

	const form = connectSession.form;
	const locked = $derived(connectSession.locked);
	const selected = $derived(connectSession.selectedMode);
	let confirmOpen = $state(false);
	let pending = $state<{ config: ConnectConfig; mode: TouchMode; warning: MessageKey } | null>(
		null
	);

	function choose(config: ConnectConfig, mode: TouchMode) {
		if (locked) return;
		const warning =
			mode === 'adb' && selected[0] !== 'adb'
				? 'Web.Connection.AdbHelp'
				: config === 'LDPlayer' && mode === 'maatouch'
					? 'Web.Connection.LDWarning'
					: null;
		if (warning) {
			pending = { config, mode, warning };
			confirmOpen = true;
			return;
		}
		form.config = config;
		form.touch_mode = mode;
	}

	function chooseConfig(value: string) {
		const config = CONFIGS.find((v) => v === value);
		if (config && config !== form.config) choose(config, selected[0]);
	}

	function chooseMode(value: string) {
		const mode = connectSession.modes.find(([v]) => v === value);
		if (mode && mode[0] !== selected[0]) choose(form.config, mode[0]);
	}

	function applyChoice() {
		if (pending && !locked) {
			form.config = pending.config;
			form.touch_mode = pending.mode;
		}
		confirmOpen = false;
	}

	// 静态预设 chips，不做模拟器自动探测（P1 backlog）
	const ADDRESS_PRESETS = [
		{ labelKey: 'Web.Connection.Preset.GenericAdb', value: '127.0.0.1:5555' },
		{ labelKey: 'Connection.Config.MuMu', value: '127.0.0.1:16384' },
		{ labelKey: 'Connection.Config.LDPlayer', value: 'emulator-5554' }
	] as const satisfies readonly { labelKey: MessageKey; value: string }[];

	const EXTRAS_PLACEHOLDER = '{"control_unit":"MaaLinuxControlUnit"}';

	// ---- 演示模式 banner（仅 Stub 显示，关闭状态保存在 sessionStorage）----

	const BANNER_KEY = 'maaweb.stub-banner-dismissed';
	let bannerDismissed = $state(sessionStorage.getItem(BANNER_KEY) === '1');

	function dismissBanner() {
		sessionStorage.setItem(BANNER_KEY, '1');
		bannerDismissed = true;
	}

	// ---- 派生态 ----

	const snapshot = $derived(getStatus());
	const showBanner = $derived(snapshot?.core_mode === 'stub' && !bannerDismissed);
	const extrasCheck = $derived(connectSession.parseExtras());
	const extrasInvalid = $derived(!extrasCheck.ok && connectSession.form.extras.trim().length > 0);
	const phase = $derived(connectSession.phase);
	const invalidPath = $derived(
		phase === 'failed' && connectSession.result?.key === 'Web.Connection.Error.InvalidAdbPath'
	);
	const showResult = $derived(phase !== 'idle');

	// 配置预填（loadForm 只执行一次）
	$effect(() => {
		void connectSession.loadForm();
	});

	// 连接过程日志滚动跟随（复用 debug 页的"贴近底部才跟随"策略）
	let logEl: HTMLDivElement | null = $state(null);
	$effect(() => {
		if (connectSession.log.length === 0) return;
		const el = logEl;
		if (!el) {
			return;
		}
		const nearBottom = el.scrollHeight - el.scrollTop - el.clientHeight < 48;
		if (nearBottom) {
			queueMicrotask(() => el.scrollTo({ top: el.scrollHeight }));
		}
	});
</script>

<div class="flex flex-col gap-4">
	{#if showBanner}
		<Alert.Root>
			<TriangleAlertIcon />
			<Alert.Title>{t('Web.Connection.StubBanner.Title')}</Alert.Title>
			<Alert.Description>{t('Web.Connection.StubBanner.Description')}</Alert.Description>
			<Alert.Action>
				<Button
					variant="ghost"
					size="icon"
					aria-label={t('Web.Connection.StubBanner.Dismiss')}
					onclick={dismissBanner}
				>
					<XIcon />
				</Button>
			</Alert.Action>
		</Alert.Root>
	{/if}

	<Card.Root>
		<Card.Header>
			<Card.Title>{t('Settings.Connection.Title')}</Card.Title>
			<Card.Description>{t('Web.Connection.Description')}</Card.Description>
			<Card.Action>
				<Badge variant={snapshot?.connected ? 'default' : 'secondary'}>
					{snapshot?.connected ? t('Web.Connection.Connected') : t('Web.Connection.NotConnected')}
				</Badge>
			</Card.Action>
		</Card.Header>
		<Card.Content>
			<Field.FieldGroup>
				<Field.Field data-disabled={locked}>
					<Field.FieldLabel for="connect-config">{t('Connection.Config')}</Field.FieldLabel>
					<Select.Root type="single" disabled={locked} bind:value={() => form.config, chooseConfig}>
						<Select.Trigger id="connect-config" class="w-full">
							<span class="truncate">{t(configLabel(form.config))}</span>
						</Select.Trigger>
						<Select.Content>
							<Select.Group>
								{#each CONFIGS as config (config)}
									<Select.Item
										value={config}
										label={t(configLabel(config))}
										disabled={(config === 'PC' || config === 'MuMuArm') &&
											snapshot?.platform !== 'windows'}
									/>
								{/each}
							</Select.Group>
						</Select.Content>
					</Select.Root>
				</Field.Field>
				<Field.Field data-disabled={locked} data-invalid={invalidPath}>
					<Field.FieldLabel for="adb-path">{t('Connection.AdbPath')}</Field.FieldLabel>
					<Input
						id="adb-path"
						disabled={locked}
						aria-invalid={invalidPath}
						bind:value={form.adb_path}
						oninput={() => {
							if (invalidPath) connectSession.phase = 'idle';
						}}
						placeholder={t('Web.Connection.AdbPathPlaceholder')}
					/>
					{#if invalidPath}
						<Field.FieldError>
							{t('Web.Connection.Error.InvalidAdbPath')}
						</Field.FieldError>
					{/if}
				</Field.Field>
				<Field.Field>
					<Field.FieldLabel for="address">{t('Connection.Address')}</Field.FieldLabel>
					<Input
						id="address"
						disabled={locked}
						bind:value={form.address}
						onblur={() => (form.address = normalizeAddress(form.address))}
						placeholder={t('Web.Connection.AddressPlaceholder')}
					/>
					<div class="flex flex-wrap gap-1.5">
						{#each ADDRESS_PRESETS as preset (preset.value)}
							<Button
								variant="secondary"
								size="sm"
								disabled={locked}
								onclick={() => (form.address = preset.value)}
							>
								{t(preset.labelKey)}
							</Button>
						{/each}
					</div>
					{#if form.address_history.length}
						<Collapsible.Root>
							<Collapsible.Trigger
								disabled={locked}
								class="flex items-center gap-1 text-sm text-muted-foreground"
							>
								{t('Web.Connection.History')}<ChevronDownIcon class="size-4" />
							</Collapsible.Trigger>
							<Collapsible.Content class="mt-2 max-h-44 overflow-auto">
								{#each form.address_history as address, index (address)}
									<div class="flex items-center gap-1">
										<Button
											variant="ghost"
											size="sm"
											class="min-w-0 flex-1 justify-start"
											disabled={locked}
											onclick={() => (form.address = address)}
										>
											<span class="truncate">{address}</span>
										</Button>
										<Button
											variant="ghost"
											size="icon-sm"
											disabled={locked}
											aria-label={t('Web.Connection.DeleteAddress', { address })}
											onclick={() => form.address_history.splice(index, 1)}
										>
											<XIcon />
										</Button>
									</div>
								{/each}
							</Collapsible.Content>
						</Collapsible.Root>
					{/if}
				</Field.Field>

				<Field.Field data-disabled={locked}>
					<Field.FieldLabel for="touch-mode">{t('Connection.TouchMode')}</Field.FieldLabel>
					<Select.Root type="single" disabled={locked} bind:value={() => selected[0], chooseMode}>
						<Select.Trigger id="touch-mode" class="w-full">
							<span class="truncate">{t(selected[1])}</span>
						</Select.Trigger>
						<Select.Content>
							<Select.Group>
								{#each connectSession.modes as [mode, label] (mode)}
									<Select.Item value={mode} label={t(label)} />
								{/each}
							</Select.Group>
						</Select.Content>
					</Select.Root>
					<Field.FieldDescription>{t(selected[2])}</Field.FieldDescription>
					{#if form.touch_mode !== selected[0]}
						<Field.FieldDescription>
							{t('Web.Connection.Fallback', { mode: form.touch_mode })}
						</Field.FieldDescription>
					{/if}
				</Field.Field>
				<Collapsible.Root>
					<Collapsible.Trigger
						disabled={locked}
						class="group flex items-center gap-1 text-sm text-muted-foreground transition-colors hover:text-foreground"
					>
						<ChevronDownIcon
							class="size-4 transition-transform group-data-[state=open]:rotate-180"
						/>
						{t('Web.Connection.Advanced')}
					</Collapsible.Trigger>
					<Collapsible.Content>
						<Field.FieldGroup class="mt-4">
							<Field.FieldSet>
								<Field.FieldLegend>{t('Web.Connection.SaveOnly')}</Field.FieldLegend>
								{#each ADVANCED as [key, label, help] (key)}
									<Field.Field orientation="horizontal" data-disabled={locked}>
										<Checkbox id={key} disabled={locked} bind:checked={form[key]} />
										<Field.FieldContent>
											<Field.FieldLabel for={key}>{t(label)}</Field.FieldLabel>
											<Field.FieldDescription>{t(help)}</Field.FieldDescription>
										</Field.FieldContent>
									</Field.Field>
								{/each}
							</Field.FieldSet>
							<Field.Field data-invalid={extrasInvalid}>
								<Field.FieldLabel for="extras">{t('Web.Connection.ExtrasLabel')}</Field.FieldLabel>
								<Textarea
									id="extras"
									disabled={locked}
									bind:value={form.extras}
									placeholder={EXTRAS_PLACEHOLDER}
									aria-invalid={extrasInvalid}
									rows={4}
									class="font-mono text-xs"
								/>
								{#if extrasInvalid}
									<Field.FieldError>{extrasCheck.ok ? '' : tm(extrasCheck.error)}</Field.FieldError>
								{:else}
									<Field.FieldDescription>
										{t('Web.Connection.ExtrasDescription')}
									</Field.FieldDescription>
								{/if}
							</Field.Field>
						</Field.FieldGroup>
					</Collapsible.Content>
				</Collapsible.Root>
			</Field.FieldGroup>
		</Card.Content>
		<Card.Footer class="flex-col items-stretch gap-3">
			{#if snapshot?.running || snapshot?.starting}
				<p class="text-sm text-muted-foreground">
					{t('Web.Connection.Locked')}
				</p>
			{/if}
			<Button class="w-full" disabled={locked} onclick={() => void connectSession.submit()}>
				{#if phase === 'pending'}
					<Spinner data-icon="inline-start" />
					{t('Connection.Connecting')}
				{:else}
					{snapshot?.connected ? t('Web.Connection.Reconnect') : t('Web.Connection.Connect')}
				{/if}
			</Button>

			{#if showResult && !invalidPath}
				<div class="flex items-start gap-2 rounded-lg border px-3 py-2 text-sm" data-phase={phase}>
					{#if phase === 'pending'}
						<Spinner class="mt-0.5" />
					{:else if phase === 'success'}
						<CircleCheckIcon class="mt-0.5 text-emerald-600 dark:text-emerald-400" />
					{:else if phase === 'failed'}
						<CircleXIcon class="mt-0.5 text-destructive" />
					{:else}
						<CircleHelpIcon class="mt-0.5 text-muted-foreground" />
					{/if}
					<span class="min-w-0 break-all">{connectSession.resultText}</span>
				</div>
				{#if connectSession.persistWarning}
					<p class="text-xs text-muted-foreground">
						{tm(connectSession.persistWarning)}
					</p>
				{/if}
				<!-- 本次连接过程日志（失败原因 why 直接可见） -->
				<div
					bind:this={logEl}
					class="max-h-56 overflow-y-auto rounded-lg border bg-card font-mono text-xs"
				>
					{#each connectSession.log as line (line.id)}
						<div class="flex items-start gap-2 border-b px-3 py-1.5 last:border-b-0">
							<span class="shrink-0 text-muted-foreground tabular-nums">
								{formatClock(line.at)}
							</span>
							<span class="shrink-0">{line.what}</span>
							{#if line.why}
								<span class="min-w-0 break-all text-destructive">{line.why}</span>
							{/if}
						</div>
					{:else}
						<p class="p-3 font-sans text-muted-foreground">
							{t('Web.Connection.WaitingEvents')}
						</p>
					{/each}
				</div>
			{/if}
		</Card.Footer>
	</Card.Root>
</div>

<AlertDialog.Root bind:open={confirmOpen}>
	<AlertDialog.Content>
		<AlertDialog.Header>
			<AlertDialog.Title>{t('Web.Connection.ConfirmMode')}</AlertDialog.Title>
			<AlertDialog.Description>{pending ? t(pending.warning) : ''}</AlertDialog.Description>
		</AlertDialog.Header>
		<AlertDialog.Footer>
			<AlertDialog.Cancel>{t('Common.Cancel')}</AlertDialog.Cancel>
			<AlertDialog.Action disabled={locked} onclick={applyChoice}>
				{t('Common.Ok')}
			</AlertDialog.Action>
		</AlertDialog.Footer>
	</AlertDialog.Content>
</AlertDialog.Root>
