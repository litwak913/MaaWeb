<script lang="ts">
	import { onMount } from 'svelte';
	import PlusIcon from '@lucide/svelte/icons/plus';
	import XIcon from '@lucide/svelte/icons/x';
	import { recruitTags } from '$lib/api/recruit-tags.svelte.js';
	import * as Alert from '$lib/components/ui/alert/index.js';
	import { Badge } from '$lib/components/ui/badge/index.js';
	import { Button } from '$lib/components/ui/button/index.js';
	import * as Command from '$lib/components/ui/command/index.js';
	import * as Popover from '$lib/components/ui/popover/index.js';
	import { Spinner } from '$lib/components/ui/spinner/index.js';
	import { getLocale, t } from '$lib/i18n/index.svelte.js';
	import { normalizedTags, type TagField } from '$lib/tasks/recruit-params.js';

	let {
		field,
		selected,
		disabled,
		label,
		onchange
	}: {
		field: TagField;
		selected: string[];
		disabled: boolean;
		label: string;
		onchange: (next: string[]) => void;
	} = $props();

	onMount(() => {
		void recruitTags.load();
	});
	const options = $derived.by(() => {
		const catalog = recruitTags.catalog;
		if (!catalog?.available) return [];
		const byId = new Map(catalog.tags.map((tag) => [tag.id, tag]));
		const prefer = field === 'first_tags';
		const ids = prefer ? catalog.prefer_tag_ids : [...byId.keys()];
		return ids.flatMap((id) => {
			const tag = byId.get(id);
			if (!tag) return [];
			return [
				{
					id,
					value: prefer ? tag.client_name : id,
					label: tag.labels[getLocale()] ?? tag.client_name,
					keywords: [tag.client_name, id]
				}
			];
		});
	});
	const labels = $derived(new Map(options.map((option) => [option.value, option.label])));
	const values = $derived(normalizedTags(selected));

	function toggle(value: string): void {
		if (disabled) return;
		onchange(values.includes(value) ? values.filter((v) => v !== value) : [...values, value]);
	}
</script>

<div class="flex flex-wrap items-center gap-1.5">
	{#each selected as tag, index (index)}
		{@const text = labels.get(tag) ?? tag}
		<Badge variant={labels.has(tag) ? 'secondary' : 'outline'} class="h-auto max-w-full">
			<span class="truncate" title={tag}>{text}</span>
			<Button
				type="button"
				variant="ghost"
				size="icon-xs"
				{disabled}
				aria-label={t('Web.Recruit.Remove', { tag: text })}
				onclick={() => onchange(normalizedTags(selected.filter((_, i) => i !== index)))}
			>
				<XIcon />
			</Button>
		</Badge>
	{/each}
	{#if recruitTags.loading}
		<Spinner aria-label={t('Web.Tasks.Loading')} />
	{:else if options.length}
		<Popover.Root>
			<Popover.Trigger>
				{#snippet child({ props })}
					<Button
						{...props}
						type="button"
						variant="outline"
						size="sm"
						{disabled}
						aria-label="{label} · {t('Web.Recruit.Add')}"
					>
						<PlusIcon data-icon="inline-start" />
						{t('Web.Recruit.Add')}
					</Button>
				{/snippet}
			</Popover.Trigger>
			<Popover.Content align="start" class="max-w-[calc(100vw-2rem)] p-0">
				<Command.Root>
					<Command.Input
						placeholder={t('Web.Recruit.Search')}
						aria-label={t('Web.Recruit.Search')}
					/>
					<Command.List class="max-h-[min(16rem,45vh)]">
						<Command.Empty>{t('Web.Recruit.NoResults')}</Command.Empty>
						<Command.Group>
							{#each options as option (option.id)}
								<Command.Item
									value={option.id}
									keywords={[option.label, ...option.keywords]}
									data-checked={values.includes(option.value)}
									onSelect={() => toggle(option.value)}
								>
									{option.label}
								</Command.Item>
							{/each}
						</Command.Group>
					</Command.List>
				</Command.Root>
			</Popover.Content>
		</Popover.Root>
	{:else}
		<Alert.Root>
			<Alert.Description>
				{t('Web.Recruit.Unavailable')}
				<Button type="button" size="sm" variant="outline" onclick={() => recruitTags.load()}>
					{t('Web.Recruit.Retry')}
				</Button>
			</Alert.Description>
		</Alert.Root>
	{/if}
</div>
