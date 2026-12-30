<script lang="ts">
	import PackageIcon from '@lucide/svelte/icons/package';
	import { apiFetchBlob } from '$lib/api/client.js';
	import type { ResourceItem } from '$lib/api/types.js';

	let { item, class: className }: { item: ResourceItem; class?: string } = $props();
	let canvas: HTMLCanvasElement;
	let loaded = $state(false);

	async function draw(id: string, signal: AbortSignal) {
		const blob = await apiFetchBlob(`/api/resources/items/${encodeURIComponent(id)}/icon`, {
			signal
		});
		const image = await createImageBitmap(blob);
		try {
			if (signal.aborted) return;
			const ctx = canvas.getContext('2d');
			if (!ctx) return;
			canvas.width = image.width;
			canvas.height = image.height;
			ctx.drawImage(image, 0, 0);
			// 对齐 ItemListHelper.ProcessBlackToTransparent，只去掉纯黑背景。
			const pixels = ctx.getImageData(0, 0, image.width, image.height);
			const data = pixels.data;
			for (let i = 0; i < data.length; i += 4) {
				if ((data[i] | data[i + 1] | data[i + 2]) === 0) data[i + 3] = 0;
			}
			ctx.putImageData(pixels, 0, 0);
			loaded = true;
		} finally {
			image.close();
		}
	}

	$effect(() => {
		loaded = false;
		if (!item.has_icon) return;
		const controller = new AbortController();
		void draw(item.id, controller.signal).catch(() => {
			/* 请求被取消或解码失败时保留占位 */
		});
		return () => controller.abort();
	});
</script>

<span class={className} aria-hidden="true">
	<canvas bind:this={canvas} hidden={!loaded} class="size-full object-contain"></canvas>
	{#if !loaded}
		<span class="flex size-full items-center justify-center text-muted-foreground">
			<PackageIcon />
		</span>
	{/if}
</span>
