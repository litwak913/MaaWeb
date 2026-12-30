<script lang="ts">
	import * as Alert from '$lib/components/ui/alert/index.js';
	import * as Field from '$lib/components/ui/field/index.js';
	import { Button } from '$lib/components/ui/button/index.js';
	import { Input } from '$lib/components/ui/input/index.js';
	import { Spinner } from '$lib/components/ui/spinner/index.js';
	import TriangleAlertIcon from '@lucide/svelte/icons/triangle-alert';
	import PlayIcon from '@lucide/svelte/icons/play';
	import SquareIcon from '@lucide/svelte/icons/square';
	import { navigate } from 'sv-router/generated';
	import { cn } from '$lib/utils.js';
	import { t, tm } from '$lib/i18n/index.svelte.js';
	import { PEEP_MAX_FPS, PEEP_MIN_FPS, clampPeepFps, peepSession } from '$lib/tools/peep.svelte.js';

	let canvas: HTMLCanvasElement | null = $state(null);
	let fpsInput = $state(String(peepSession.targetFps));

	function draw(bitmap: ImageBitmap): void {
		const element = canvas;
		if (!element) {
			return;
		}
		const ctx = element.getContext('2d');
		if (!ctx) {
			return;
		}
		if (element.width !== bitmap.width || element.height !== bitmap.height) {
			element.width = bitmap.width;
			element.height = bitmap.height;
		}
		ctx.drawImage(bitmap, 0, 0);
	}

	// 离开页面/切走 Tab 即卸载：停帧并释放回调（监控不后台常驻）
	$effect(() => {
		peepSession.onFrame = draw;
		return () => {
			peepSession.onFrame = null;
			peepSession.stop();
		};
	});

	function toggle(): void {
		if (peepSession.phase === 'idle') {
			void peepSession.start();
		} else {
			peepSession.stop();
		}
	}

	function commitFps(): void {
		const raw = fpsInput.trim();
		const parsed = raw ? Number(raw) : Number.NaN;
		const next = Number.isFinite(parsed) ? clampPeepFps(parsed) : peepSession.targetFps;
		fpsInput = String(next);
		peepSession.setTargetFps(next);
	}

	function handleFpsKeydown(event: KeyboardEvent): void {
		const target = event.currentTarget as HTMLInputElement | null;
		if (event.key === 'Enter') {
			commitFps();
			target?.blur();
		} else if (event.key === 'Escape') {
			fpsInput = String(peepSession.targetFps);
			target?.blur();
		}
	}
</script>

<div class="flex min-h-0 flex-1 flex-col gap-4">
	{#if peepSession.error}
		<Alert.Root variant="destructive">
			<TriangleAlertIcon />
			<Alert.Title>{tm(peepSession.error)}</Alert.Title>
			{#if peepSession.phase === 'running'}
				<Alert.Description>{t('Web.Peep.Retrying')}</Alert.Description>
			{/if}
			{#if peepSession.errorAction === 'connection'}
				<Alert.Action>
					<Button variant="outline" size="sm" onclick={() => navigate('/settings/connection')}>
						{t('Web.Peep.GoConnection')}
					</Button>
				</Alert.Action>
			{/if}
		</Alert.Root>
	{/if}

	<div
		class="relative flex min-h-72 flex-1 items-center justify-center overflow-hidden rounded-xl border bg-muted/40"
	>
		{#if peepSession.phase === 'idle'}
			<p
				class="max-w-md px-6 text-center text-2xl font-semibold text-balance text-muted-foreground"
			>
				{t('Gacha.Peep.Tip')}
			</p>
		{:else if peepSession.phase === 'connecting'}
			<div class="flex flex-col items-center gap-3 text-muted-foreground">
				<Spinner class="size-6" />
				<p class="text-sm">{t('Web.Peep.Connecting')}</p>
			</div>
		{:else}
			<canvas
				bind:this={canvas}
				class={cn('h-full w-full object-contain', !peepSession.hasFrame && 'invisible')}
				aria-label={t('Gacha.Peep.Title')}
			></canvas>
			{#if !peepSession.hasFrame}
				<div class="absolute inset-0 flex items-center justify-center text-muted-foreground">
					<Spinner class="size-6" />
				</div>
			{:else}
				<div
					class="absolute top-3 left-3 rounded-md bg-background/80 px-2 py-0.5 font-mono text-xs font-semibold text-foreground shadow-sm backdrop-blur-sm"
				>
					{t('Web.Peep.FpsBadge', { fps: peepSession.actualFps.toFixed(2) })}
				</div>
			{/if}
		{/if}
	</div>

	<div class="flex flex-wrap items-end justify-center gap-3">
		<Button size="lg" class="min-w-36" onclick={toggle}>
			{#if peepSession.phase === 'idle'}
				<PlayIcon data-icon="inline-start" />
				{t('Web.Peep.Start')}
			{:else}
				<SquareIcon data-icon="inline-start" />
				{t('Web.Peep.Stop')}
			{/if}
		</Button>

		<Field.Field orientation="horizontal" class="w-auto">
			<Field.FieldLabel for="peep-target-fps">
				{t('Gacha.Peep.TargetFps')}
			</Field.FieldLabel>
			<Input
				id="peep-target-fps"
				type="number"
				min={PEEP_MIN_FPS}
				max={PEEP_MAX_FPS}
				step="1"
				class="w-20"
				value={fpsInput}
				oninput={(event: Event) => {
					fpsInput = (event.currentTarget as HTMLInputElement).value;
				}}
				onchange={commitFps}
				onblur={commitFps}
				onkeydown={handleFpsKeydown}
			/>
		</Field.Field>
	</div>
</div>
