<script lang="ts">
	import { acquireAvatar, operatorName } from '$lib/api/operators.svelte.js';
	import type { Operator } from '$lib/api/types.js';
	import * as Avatar from '$lib/components/ui/avatar/index.js';

	let { operator, class: className }: { operator: Operator; class?: string } = $props();
	let src = $state<string>();
	const name = $derived(operatorName(operator));

	$effect(() => {
		src = undefined;
		if (!operator.has_avatar) return;
		const request = acquireAvatar(operator);
		let active = true;
		let url: string | undefined;
		void request.blob.then(
			(blob) => {
				if (!active) return;
				url = URL.createObjectURL(blob);
				src = url;
			},
			() => {
				/* 文件已移除或请求失败时保留占位 */
			}
		);
		return () => {
			active = false;
			request.release();
			if (url) URL.revokeObjectURL(url);
		};
	});
</script>

<Avatar.Root class={className}>
	<Avatar.Image {src} alt={name} />
	<Avatar.Fallback>{Array.from(name).slice(0, 2).join('')}</Avatar.Fallback>
</Avatar.Root>
