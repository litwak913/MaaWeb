<script lang="ts">
	import * as Alert from "$lib/components/ui/alert/index.js";
	import * as Card from "$lib/components/ui/card/index.js";
	import * as Collapsible from "$lib/components/ui/collapsible/index.js";
	import * as Field from "$lib/components/ui/field/index.js";
	import * as Select from "$lib/components/ui/select/index.js";
	import { Badge } from "$lib/components/ui/badge/index.js";
	import { Button } from "$lib/components/ui/button/index.js";
	import { Spinner } from "$lib/components/ui/spinner/index.js";
	import { Input } from "$lib/components/ui/input/index.js";
	import { Textarea } from "$lib/components/ui/textarea/index.js";
	import TriangleAlertIcon from "@lucide/svelte/icons/triangle-alert";
	import XIcon from "@lucide/svelte/icons/x";
	import ChevronDownIcon from "@lucide/svelte/icons/chevron-down";
	import CircleCheckIcon from "@lucide/svelte/icons/circle-check";
	import CircleXIcon from "@lucide/svelte/icons/circle-x";
	import CircleHelpIcon from "@lucide/svelte/icons/circle-help";
	import { getStatus } from "$lib/api/status.svelte.js";
	import { connectSession } from "$lib/api/connect.svelte.js";
	import {
		formatClock,
		t,
		tm,
		type MessageKey,
	} from "$lib/i18n/index.svelte.js";

	// ---- 常量（取值域事实来源：core AsstTypes.h / MaaService.AsstTaskType）----
	// 文案键：客户端类型/触控模式复用 MaaWpfGui 同名键，MaaFw 为 MaaWeb 自有

	const CLIENT_TYPES = [
		{ value: "Official", labelKey: "Settings.Game.ClientType.Official" },
		{ value: "Bilibili", labelKey: "Settings.Game.ClientType.Bilibili" },
		{ value: "YoStarEN", labelKey: "Settings.Game.ClientType.YoStarEN" },
		{ value: "YoStarJP", labelKey: "Settings.Game.ClientType.YoStarJP" },
		{ value: "YoStarKR", labelKey: "Settings.Game.ClientType.YoStarKR" },
		{ value: "txwy", labelKey: "Settings.Game.ClientType.Txwy" },
	] as const satisfies readonly { value: string; labelKey: MessageKey }[];

	const TOUCH_MODES = [
		{ value: "adb", labelKey: "Connection.TouchMode.AdbInput" },
		{ value: "maatouch", labelKey: "Connection.TouchMode.MaaTouch" },
		{ value: "minitouch", labelKey: "Connection.TouchMode.MiniTouch" },
		{ value: "MumuExtras", labelKey: "Connection.TouchMode.MumuExtras" },
		{ value: "ModAvdExtras", labelKey: "Connection.TouchMode.ModAvdExtras" },
		{ value: "MaaFw", labelKey: "Web.Connection.TouchMode.MaaFw" },
	] as const satisfies readonly { value: string; labelKey: MessageKey }[];

	// Q8 裁决：静态预设 chips，不做模拟器自动探测（P1 backlog）
	const ADDRESS_PRESETS = [
		{ labelKey: "Web.Connection.Preset.GenericAdb", value: "127.0.0.1:5555" },
		{ labelKey: "Connection.Config.MuMu", value: "127.0.0.1:16384" },
		{ labelKey: "Connection.Config.LDPlayer", value: "emulator-5554" },
	] as const satisfies readonly { labelKey: MessageKey; value: string }[];

	const EXTRAS_PLACEHOLDER = '{"control_unit":"MaaLinuxControlUnit"}';

	// ---- 演示模式 banner（Q4 裁决：仅 stub 出现；Q10：session 内关闭，重载复现）----

	const BANNER_KEY = "maaweb.stub-banner-dismissed";
	let bannerDismissed = $state(sessionStorage.getItem(BANNER_KEY) === "1");

	function dismissBanner() {
		sessionStorage.setItem(BANNER_KEY, "1");
		bannerDismissed = true;
	}

	// ---- 派生态 ----

	const snapshot = $derived(getStatus());
	const showBanner = $derived(snapshot?.core_mode === "stub" && !bannerDismissed);
	const extrasCheck = $derived(connectSession.parseExtras());
	const extrasInvalid = $derived(!extrasCheck.ok && connectSession.form.extras.trim().length > 0);
	const phase = $derived(connectSession.phase);
	const showResult = $derived(phase !== "idle");

	// 配置预填（Q3：connection 四字段，loadForm 自带一次性守卫）
	$effect(() => {
		void connectSession.loadForm();
	});

	// 连接过程日志滚动跟随（复用 debug 页的"贴近底部才跟随"策略）
	let logEl: HTMLDivElement | null = $state(null);
	$effect(() => {
		connectSession.log.length;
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
			<Alert.Title>{t("Web.Connection.StubBanner.Title")}</Alert.Title>
			<Alert.Description>{t("Web.Connection.StubBanner.Description")}</Alert.Description>
			<Alert.Action>
				<Button
					variant="ghost"
					size="icon"
					aria-label={t("Web.Connection.StubBanner.Dismiss")}
					onclick={dismissBanner}
				>
					<XIcon />
				</Button>
			</Alert.Action>
		</Alert.Root>
	{/if}

	<Card.Root>
		<Card.Header>
			<Card.Title>{t("Settings.Connection.Title")}</Card.Title>
			<Card.Description>{t("Web.Connection.Description")}</Card.Description>
			<Card.Action>
				<Badge variant={snapshot?.connected ? "default" : "secondary"}>
					{snapshot?.connected
						? t("Web.Connection.Connected")
						: t("Web.Connection.NotConnected")}
				</Badge>
			</Card.Action>
		</Card.Header>
		<Card.Content>
			<Field.FieldGroup>
				<Field.Field>
					<Field.FieldLabel for="adb-path">{t("Connection.AdbPath")}</Field.FieldLabel>
					<Input
						id="adb-path"
						bind:value={connectSession.form.adb_path}
						placeholder={t("Web.Connection.AdbPathPlaceholder")}
					/>
				</Field.Field>

				<Field.Field>
					<Field.FieldLabel for="address">{t("Connection.Address")}</Field.FieldLabel>
					<Input
						id="address"
						bind:value={connectSession.form.address}
						placeholder={t("Web.Connection.AddressPlaceholder")}
					/>
					<div class="flex flex-wrap gap-1.5">
						{#each ADDRESS_PRESETS as preset (preset.value)}
							<button
								type="button"
								class="bg-secondary text-secondary-foreground hover:bg-secondary/80 rounded-full px-2.5 py-0.5 text-xs transition-colors"
								onclick={() => (connectSession.form.address = preset.value)}
							>
								{t(preset.labelKey)}
							</button>
						{/each}
					</div>
				</Field.Field>

				<Field.Field>
					<Field.FieldLabel>{t("Settings.Game.ClientType")}</Field.FieldLabel>
					<Select.Root type="single" bind:value={connectSession.form.client_type}>
						<Select.Trigger class="w-full">
							<Select.Value placeholder={t("Web.Connection.SelectClientType")} />
						</Select.Trigger>
						<Select.Content>
							{#each CLIENT_TYPES as ct (ct.value)}
								<Select.Item value={ct.value} label={t(ct.labelKey)} />
							{/each}
						</Select.Content>
					</Select.Root>
				</Field.Field>

				<Field.Field>
					<Field.FieldLabel>{t("Connection.TouchMode")}</Field.FieldLabel>
					<Select.Root type="single" bind:value={connectSession.form.touch_mode}>
						<Select.Trigger class="w-full">
							<Select.Value placeholder={t("Web.Connection.SelectTouchMode")} />
						</Select.Trigger>
						<Select.Content>
							{#each TOUCH_MODES as mode (mode.value)}
								<Select.Item value={mode.value} label={t(mode.labelKey)} />
							{/each}
						</Select.Content>
					</Select.Root>
					<Field.FieldDescription>
						{t("Web.Connection.TouchMode.Description")}
					</Field.FieldDescription>
				</Field.Field>

				<Collapsible.Root>
					<Collapsible.Trigger
						class="group text-muted-foreground hover:text-foreground flex items-center gap-1 text-sm transition-colors"
					>
						<ChevronDownIcon class="size-4 transition-transform group-data-[state=open]:rotate-180" />
						{t("Web.Connection.AdvancedExtras")}
					</Collapsible.Trigger>
					<Collapsible.Content>
						<Field.Field data-invalid={extrasInvalid}>
							<Field.FieldLabel for="extras">{t("Web.Connection.ExtrasLabel")}</Field.FieldLabel>
							<Textarea
								id="extras"
								bind:value={connectSession.form.extras}
								placeholder={EXTRAS_PLACEHOLDER}
								aria-invalid={extrasInvalid}
								rows={4}
								class="font-mono text-xs"
							/>
							{#if extrasInvalid}
								<Field.FieldError>{extrasCheck.ok ? "" : tm(extrasCheck.error)}</Field.FieldError>
							{:else}
								<Field.FieldDescription>
									{t("Web.Connection.ExtrasDescription")}
								</Field.FieldDescription>
							{/if}
						</Field.Field>
					</Collapsible.Content>
				</Collapsible.Root>
			</Field.FieldGroup>
		</Card.Content>
		<Card.Footer class="flex-col items-stretch gap-3">
			<Button
				class="w-full"
				disabled={phase === "pending"}
				onclick={() => void connectSession.submit()}
			>
				{#if phase === "pending"}
					<Spinner data-icon="inline-start" />
					{t("Connection.Connecting")}
				{:else}
					{snapshot?.connected
						? t("Web.Connection.Reconnect")
						: t("Web.Connection.Connect")}
				{/if}
			</Button>

			{#if showResult}
				<div
					class="flex items-start gap-2 rounded-lg border px-3 py-2 text-sm"
					data-phase={phase}
				>
					{#if phase === "pending"}
						<Spinner class="mt-0.5" />
					{:else if phase === "success"}
						<CircleCheckIcon class="mt-0.5 text-emerald-600 dark:text-emerald-400" />
					{:else if phase === "failed"}
						<CircleXIcon class="mt-0.5 text-destructive" />
					{:else}
						<CircleHelpIcon class="text-muted-foreground mt-0.5" />
					{/if}
					<span class="min-w-0 break-all">{connectSession.resultText}</span>
				</div>
				{#if connectSession.persistWarning}
					<p class="text-muted-foreground text-xs">
						{tm(connectSession.persistWarning)}
					</p>
				{/if}
				<!-- Q7 裁决：本次连接过程日志（失败原因 why 直接可见） -->
				<div
					bind:this={logEl}
					class="bg-card max-h-56 overflow-y-auto rounded-lg border font-mono text-xs"
				>
					{#each connectSession.log as line (line.id)}
						<div class="flex items-start gap-2 border-b px-3 py-1.5 last:border-b-0">
							<span class="text-muted-foreground shrink-0 tabular-nums">
								{formatClock(line.at)}
							</span>
							<span class="shrink-0">{line.what}</span>
							{#if line.why}
								<span class="text-destructive min-w-0 break-all">{line.why}</span>
							{/if}
						</div>
					{:else}
						<p class="text-muted-foreground p-3 font-sans">
							{t("Web.Connection.WaitingEvents")}
						</p>
					{/each}
				</div>
			{/if}
		</Card.Footer>
	</Card.Root>
</div>
