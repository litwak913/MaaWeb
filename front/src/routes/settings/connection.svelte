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

	// ---- 常量（取值域事实来源：core AsstTypes.h / MaaService.AsstTaskType）----

	const CLIENT_TYPES = [
		{ value: "Official", label: "官服" },
		{ value: "Bilibili", label: "B 服" },
		{ value: "YoStarEN", label: "国际服（英文）" },
		{ value: "YoStarJP", label: "日服" },
		{ value: "YoStarKR", label: "韩服" },
		{ value: "txwy", label: "台服（繁中）" },
	] as const;

	const TOUCH_MODES = [
		{ value: "adb", label: "ADB" },
		{ value: "maatouch", label: "MaaTouch" },
		{ value: "minitouch", label: "MiniTouch" },
		{ value: "MumuExtras", label: "MuMu 12（Extras）" },
		{ value: "ModAvdExtras", label: "ModAvdExtras" },
		{ value: "MaaFw", label: "MaaFw（MaaFramework）" },
	] as const;

	// Q8 裁决：静态预设 chips，不做模拟器自动探测（P1 backlog）
	const ADDRESS_PRESETS = [
		{ label: "Waydroid / 通用 adb", value: "127.0.0.1:5555" },
		{ label: "MuMu 12", value: "127.0.0.1:16384" },
		{ label: "雷电", value: "emulator-5554" },
	] as const;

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
			<Alert.Title>演示模式（Stub）</Alert.Title>
			<Alert.Description>
				当前 daemon 以 Stub 假体运行，连接与任务均为回放模拟。以
				<code class="bg-muted rounded px-1 py-0.5 font-mono text-xs">--core-dir</code>
				启动参数指向真实 MaaCore 目录（或设
				<code class="bg-muted rounded px-1 py-0.5 font-mono text-xs">MAA_CORE_DIR</code>）可切换为 native。
			</Alert.Description>
			<Alert.Action>
				<Button variant="ghost" size="icon" aria-label="关闭演示模式提示" onclick={dismissBanner}>
					<XIcon />
				</Button>
			</Alert.Action>
		</Alert.Root>
	{/if}

	<Card.Root>
		<Card.Header>
			<Card.Title>连接</Card.Title>
			<Card.Description>
				配置 adb 与模拟器连接参数；重复连接为重连语义（任务运行中会被拒绝）。
			</Card.Description>
			<Card.Action>
				<Badge variant={snapshot?.connected ? "default" : "secondary"}>
					{snapshot?.connected ? "已连接" : "未连接"}
				</Badge>
			</Card.Action>
		</Card.Header>
		<Card.Content>
			<Field.FieldGroup>
				<Field.Field>
					<Field.FieldLabel for="adb-path">adb 路径</Field.FieldLabel>
					<Input
						id="adb-path"
						bind:value={connectSession.form.adb_path}
						placeholder="adb 可执行文件路径，如 /usr/bin/adb"
					/>
				</Field.Field>

				<Field.Field>
					<Field.FieldLabel for="address">连接地址</Field.FieldLabel>
					<Input
						id="address"
						bind:value={connectSession.form.address}
						placeholder="如 127.0.0.1:5555"
					/>
					<div class="flex flex-wrap gap-1.5">
						{#each ADDRESS_PRESETS as preset (preset.value)}
							<button
								type="button"
								class="bg-secondary text-secondary-foreground hover:bg-secondary/80 rounded-full px-2.5 py-0.5 text-xs transition-colors"
								onclick={() => (connectSession.form.address = preset.value)}
							>
								{preset.label}
							</button>
						{/each}
					</div>
				</Field.Field>

				<Field.Field>
					<Field.FieldLabel>客户端类型</Field.FieldLabel>
					<Select.Root type="single" bind:value={connectSession.form.client_type}>
						<Select.Trigger class="w-full">
							<Select.Value placeholder="选择客户端" />
						</Select.Trigger>
						<Select.Content>
							{#each CLIENT_TYPES as ct (ct.value)}
								<Select.Item value={ct.value} label={ct.label} />
							{/each}
						</Select.Content>
					</Select.Root>
				</Field.Field>

				<Field.Field>
					<Field.FieldLabel>触控模式</Field.FieldLabel>
					<Select.Root type="single" bind:value={connectSession.form.touch_mode}>
						<Select.Trigger class="w-full">
							<Select.Value placeholder="选择触控模式" />
						</Select.Trigger>
						<Select.Content>
							{#each TOUCH_MODES as tm (tm.value)}
								<Select.Item value={tm.value} label={tm.label} />
							{/each}
						</Select.Content>
					</Select.Root>
					<Field.FieldDescription>
						点击/滑动的注入方式。Linux MaaFramework 控制器选 MaaFw，并在下方高级选项配置 extras。
					</Field.FieldDescription>
				</Field.Field>

				<Collapsible.Root>
					<Collapsible.Trigger
						class="group text-muted-foreground hover:text-foreground flex items-center gap-1 text-sm transition-colors"
					>
						<ChevronDownIcon class="size-4 transition-transform group-data-[state=open]:rotate-180" />
						高级：extras（连接附加配置）
					</Collapsible.Trigger>
					<Collapsible.Content>
						<Field.Field data-invalid={extrasInvalid}>
							<Field.FieldLabel for="extras">extras JSON 对象</Field.FieldLabel>
							<Textarea
								id="extras"
								bind:value={connectSession.form.extras}
								placeholder={EXTRAS_PLACEHOLDER}
								aria-invalid={extrasInvalid}
								rows={4}
								class="font-mono text-xs"
							/>
							{#if extrasInvalid}
								<Field.FieldError>{extrasCheck.ok ? "" : extrasCheck.error}</Field.FieldError>
							{:else}
								<Field.FieldDescription>
									连接前透传 AsstSetConnectionExtras（name = 触控模式取值）。MaaFw 必须含
									control_unit（MaaLinuxControlUnit / MaaAndroidNativeControlUnit），可配
									target_is_pc、screen_resolution 等。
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
					连接中…
				{:else}
					{snapshot?.connected ? "重新连接" : "连接"}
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
					<p class="text-muted-foreground text-xs">{connectSession.persistWarning}</p>
				{/if}
				<!-- Q7 裁决：本次连接过程日志（失败原因 why 直接可见） -->
				<div
					bind:this={logEl}
					class="bg-card max-h-56 overflow-y-auto rounded-lg border font-mono text-xs"
				>
					{#each connectSession.log as line (line.id)}
						<div class="flex items-start gap-2 border-b px-3 py-1.5 last:border-b-0">
							<span class="text-muted-foreground shrink-0 tabular-nums">{line.at}</span>
							<span class="shrink-0">{line.what}</span>
							{#if line.why}
								<span class="text-destructive min-w-0 break-all">{line.why}</span>
							{/if}
						</div>
					{:else}
						<p class="text-muted-foreground p-3 font-sans">等待连接事件…</p>
					{/each}
				</div>
			{/if}
		</Card.Footer>
	</Card.Root>
</div>
