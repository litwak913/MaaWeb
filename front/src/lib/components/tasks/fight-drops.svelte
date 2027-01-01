<script lang="ts">
	import * as Field from '$lib/components/ui/field';
	import * as Command from '$lib/components/ui/command';
	import * as AlertDialog from '$lib/components/ui/alert-dialog';
	import * as ToggleGroup from '$lib/components/ui/toggle-group';
	import * as Popover from '$lib/components/ui/popover';
	import { Checkbox } from '$lib/components/ui/checkbox';
	import { Button } from '$lib/components/ui/button';
	import ChevronsUpDown from '@lucide/svelte/icons/chevrons-up-down';
	import ItemIcon from '$lib/components/resources/item-icon.svelte';
	import { items, itemName } from '$lib/api/items.svelte.js';
	import { t, type MessageKey } from '$lib/i18n/index.svelte.js';
	import type { TaskEntry, FightDrop } from '$lib/api/types.js';
	import { updateFight, unlimited } from '$lib/tasks/fight-params.js';
	import FightCount from './fight-count.svelte';
	import ParamHelp from './param-help.svelte';

	let {
		entry,
		running,
		onError
	}: {
		entry: TaskEntry;
		running: boolean;
		onError: (field: string, error: MessageKey | null) => void;
	} = $props();
	const gui = $derived(entry.gui?.fight);
	const raw = $derived(Object.entries((entry.params.drops ?? {}) as Record<string, number>));
	const multi = $derived(raw.length > 1);
	const target = $derived(gui?.inventory_target);
	const active = $derived(raw.length > 0 || !!target);
	const drop = $derived<FightDrop>(
		target
			? { ...target, inventory: true }
			: raw.length
				? { id: raw[0][0], count: raw[0][1] }
				: (gui?.disabled_drop ?? { id: '', count: 1 })
	);
	const stock = $derived(items.count(drop.id));
	const selected = $derived(items.byId.get(drop.id));
	const choices = $derived(
		items.catalog?.items.filter((item) => item.drop_candidate && item.available_in_client) ?? []
	);
	const locked = $derived(running && !!target);
	let open = $state(false);
	let replacing = $state(false);
	let choosing = $state(false);
	const synced = $derived(
		items.depot?.synced_at
			? t('Web.Items.Synced', {
					time: new Date(items.depot.synced_at).toLocaleString(),
					count: Object.keys(items.depot.items).length
				})
			: t('Web.Items.NoStock')
	);

	function change(next: FightDrop) {
		if (locked || !next.id) return;
		updateFight(
			entry,
			{
				inventory_target: next.inventory ? { id: next.id, count: next.count } : undefined,
				disabled_drop: undefined
			},
			{ drops: next.inventory ? undefined : { [next.id]: next.count } }
		);
		choosing = false;
	}
	function toggle(checked: boolean) {
		if (!checked) {
			choosing = false;
			if (active)
				updateFight(
					entry,
					{ disabled_drop: drop, inventory_target: undefined },
					{ drops: undefined }
				);
		} else if (drop.id && !(running && drop.inventory)) change(drop);
		else {
			choosing = true;
			open = true;
		}
	}
</script>

<Field.Field data-disabled={locked}>
	<div class="flex flex-wrap items-center gap-2">
		{#if !multi}
			<Checkbox
				id="fight-drops"
				checked={active || choosing}
				disabled={locked}
				onCheckedChange={toggle}
			/>
		{/if}
		<Field.FieldLabel for="fight-drops">{t('TaskQueue.Fight.AssignedMaterial')}</Field.FieldLabel>
		<ParamHelp text={t('TaskQueue.Fight.SpecifiedDrops.Tip')} />
		{#if multi}
			<Button variant="outline" size="sm" onclick={() => (replacing = true)}>
				{t('Web.Fight.Replace')}
			</Button>
		{:else if active || choosing}
			<Popover.Root
				{open}
				onOpenChange={(next: boolean) => {
					open = next;
					if (!next) choosing = false;
				}}
			>
				<Popover.Trigger>
					{#snippet child({ props })}
						<Button
							{...props}
							class="min-w-0 flex-1 justify-between"
							variant="outline"
							disabled={locked}
						>
							{#if selected}<ItemIcon item={selected} class="size-6 shrink-0" />{/if}
							<span class="truncate">
								{selected ? itemName(selected) : drop.id || t('Web.Items.Search')}
							</span><ChevronsUpDown data-icon="inline-end" />
						</Button>
					{/snippet}
				</Popover.Trigger>
				<Popover.Content class="w-72 max-w-[90vw] p-0">
					<Command.Root>
						<Command.Input placeholder={t('Web.Items.Search')} aria-label={t('Web.Items.Search')} />
						<Command.List class="max-h-[min(18rem,45vh)]">
							<Command.Empty>{t('Web.Items.NoResults')}</Command.Empty>
							<Command.Group>
								{#each choices as item (item.id)}
									<Command.Item
										value={item.id}
										keywords={[itemName(item), ...Object.values(item.labels)]}
										onSelect={() => {
											change({ ...drop, id: item.id, inventory: !running && drop.inventory });
											open = false;
										}}
									>
										<ItemIcon {item} class="size-6 shrink-0" />{itemName(item)}
									</Command.Item>
								{/each}
							</Command.Group>
						</Command.List>
					</Command.Root>
				</Popover.Content>
			</Popover.Root>
		{/if}
	</div>
	{#if multi}
		<Field.FieldDescription>
			{t('Web.Fight.Multiple', { count: raw.length })}
		</Field.FieldDescription>
	{:else if active}
		<div class="flex flex-wrap items-center gap-2">
			<ToggleGroup.Root
				type="single"
				variant="outline"
				value={target ? 'target' : 'amount'}
				disabled={running}
				onValueChange={(v) => {
					if (v) change({ ...drop, inventory: v === 'target' });
				}}
			>
				<ToggleGroup.Item value="amount">{t('TaskQueue.Fight.Quantity')}</ToggleGroup.Item>
				<ToggleGroup.Item value="target">{t('TaskQueue.Fight.TargetInventory')}</ToggleGroup.Item>
			</ToggleGroup.Root>
			<FightCount
				name="drops"
				label={t(target ? 'TaskQueue.Fight.TargetInventory' : 'TaskQueue.Fight.Quantity')}
				min={1}
				max={unlimited}
				value={drop.count}
				disabled={locked}
				onchange={(count: number) => change({ ...drop, count })}
				{onError}
			/>
		</div>
		{#if target}
			<div class="flex flex-wrap items-center gap-2">
				<Field.FieldDescription>
					{#if stock === null}{t('Web.Fight.NoDepot')}{:else}
						{t('Web.Items.Stock', { count: stock })} · {t('Web.Items.Need', {
							count: Math.max(0, target.count - stock)
						})}
						{#if target.count <= stock}
							· {t('Web.Fight.Enough')}{/if}
					{/if}
				</Field.FieldDescription>
				<ParamHelp text={synced} />
			</div>
		{/if}
	{/if}
	{#if !items.loading && (!choices.length || items.depotError)}
		<Field.FieldDescription>
			{!choices.length ? t('Web.Items.NoData') : t('Web.Items.NoStock')}
			<Button variant="link" size="sm" onclick={() => items.load()}>
				{t('Web.Operators.Refresh')}
			</Button>
		</Field.FieldDescription>
	{/if}
</Field.Field>
<AlertDialog.Root bind:open={replacing}>
	<AlertDialog.Content>
		<AlertDialog.Header>
			<AlertDialog.Title>{t('Web.Fight.Replace')}</AlertDialog.Title>
			<AlertDialog.Description>{t('Web.Fight.ReplaceTip')}</AlertDialog.Description>
		</AlertDialog.Header><AlertDialog.Footer>
			<AlertDialog.Cancel>{t('Common.Cancel')}</AlertDialog.Cancel>
			<AlertDialog.Action
				onclick={() => {
					replacing = false;
					change(drop);
				}}
			>
				{t('Common.Ok')}
			</AlertDialog.Action>
		</AlertDialog.Footer>
	</AlertDialog.Content>
</AlertDialog.Root>
