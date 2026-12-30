<script lang="ts">
	import { onMount } from 'svelte';
	import { SvelteMap } from 'svelte/reactivity';
	import { operators, operatorName } from '$lib/api/operators.svelte.js';
	import { recruitTags } from '$lib/api/recruit-tags.svelte.js';
	import OperatorAvatar from '$lib/components/resources/operator-avatar.svelte';
	import * as Accordion from '$lib/components/ui/accordion/index.js';
	import { Badge } from '$lib/components/ui/badge/index.js';
	import { getLocale, t } from '$lib/i18n/index.svelte.js';
	import type { RecruitCombination } from '$lib/tasks/subtask-log.js';

	let { groups }: { groups: RecruitCombination[] } = $props();
	let expanded = $state(['0']);

	onMount(() => {
		if (!operators.catalog && groups.some((group) => group.opers.some((oper) => oper.id))) {
			void operators.load();
		}
		if (!recruitTags.catalog && groups.some((group) => group.tags.length > 0)) {
			void recruitTags.load();
		}
	});

	const tagLabels = $derived.by(() => {
		const labels = new SvelteMap<string, string>();
		for (const tag of recruitTags.catalog?.tags ?? []) {
			const label = tag.labels[getLocale()] || tag.client_name;
			labels.set(tag.id, label);
			labels.set(tag.client_name, label);
		}
		return labels;
	});
</script>

{#if groups.length}
	<Accordion.Root type="multiple" bind:value={expanded}>
		{#each groups as group, index (index)}
			{@const key = String(index)}
			<Accordion.Item value={key}>
				<Accordion.Trigger class="items-center gap-2">
					<span class="flex min-w-0 flex-1 flex-wrap items-center gap-1">
						{#if group.level}
							{t('Web.Task.Field.StarLevel', { level: group.level })}
						{/if}
						{#each group.tags as tag, i (i)}
							<Badge variant="secondary" class="max-w-full">
								<span class="truncate">{tagLabels.get(tag) ?? tag}</span>
							</Badge>
						{/each}
					</span>
					<span class="text-xs whitespace-nowrap text-muted-foreground">
						{t('Web.Log.Recruit.Candidates', { count: group.opers.length })}
					</span>
				</Accordion.Trigger>
				<Accordion.Content>
					<!-- Accordion 隐藏时仍会渲染子节点，只为展开的组合挂载头像。 -->
					{#if expanded.includes(key)}
						{#if group.opers.length}
							<ul class="grid grid-cols-[repeat(auto-fit,minmax(8rem,1fr))] gap-2 text-xs">
								{#each group.opers as oper, i (i)}
									{@const operator = operators.byId.get(oper.id)}
									<li class="flex items-center gap-1">
										{#if operator}
											<OperatorAvatar {operator} class="size-6 shrink-0" />
										{/if}
										<span class="min-w-0 wrap-anywhere">
											{operator ? operatorName(operator) : oper.name}
										</span>
										{#if oper.level}
											<span class="shrink-0 text-muted-foreground">
												{t('Web.Task.Field.StarLevel', { level: oper.level })}
											</span>
										{/if}
									</li>
								{/each}
							</ul>
						{:else}
							<p class="text-xs text-muted-foreground">{t('Web.Log.Recruit.NoCandidates')}</p>
						{/if}
					{/if}
				</Accordion.Content>
			</Accordion.Item>
		{/each}
	</Accordion.Root>
{:else}
	<p class="text-xs text-muted-foreground">{t('Web.Log.Recruit.NoCandidates')}</p>
{/if}
