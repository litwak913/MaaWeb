<script lang="ts">
	import { resetScans } from '$lib/api/recognition.svelte.js';
	import { onMount } from 'svelte';
	import { toast } from 'svelte-sonner';
	import * as Card from '$lib/components/ui/card/index.js';
	import * as Field from '$lib/components/ui/field/index.js';
	import * as Select from '$lib/components/ui/select/index.js';
	import { Button } from '$lib/components/ui/button/index.js';
	import { Spinner } from '$lib/components/ui/spinner/index.js';
	import { apiFetch } from '$lib/api/client.js';
	import { apiErrorToMessage } from '$lib/api/error-message.js';
	import { refreshStatus } from '$lib/api/status.svelte.js';
	import { t, tm, type MessageKey } from '$lib/i18n/index.svelte.js';
	import type { ConfigDocument } from '$lib/api/types.js';

	const CLIENT_TYPES = [
		{ value: 'Official', labelKey: 'Settings.Game.ClientType.Official' },
		{ value: 'Bilibili', labelKey: 'Settings.Game.ClientType.Bilibili' },
		{ value: 'YoStarEN', labelKey: 'Settings.Game.ClientType.YoStarEN' },
		{ value: 'YoStarJP', labelKey: 'Settings.Game.ClientType.YoStarJP' },
		{ value: 'YoStarKR', labelKey: 'Settings.Game.ClientType.YoStarKR' },
		{ value: 'txwy', labelKey: 'Settings.Game.ClientType.Txwy' }
	] as const satisfies readonly { value: string; labelKey: MessageKey }[];

	let doc = $state<ConfigDocument | null>(null);
	let clientType = $state('Official');
	let savedClientType = $state('Official');
	let loading = $state(true);
	let saving = $state(false);

	const dirty = $derived(clientType !== savedClientType);

	function validClientType(value: unknown): value is string {
		return typeof value === 'string' && CLIENT_TYPES.some((item) => item.value === value);
	}

	async function load(): Promise<void> {
		loading = true;
		try {
			const loaded = await apiFetch<ConfigDocument>('/api/config');
			doc = loaded;
			const gameType = loaded.game?.client_type;
			const legacyType = loaded.connection?.client_type;
			const initial = validClientType(gameType)
				? gameType
				: validClientType(legacyType)
					? legacyType
					: 'Official';
			clientType = initial;
			savedClientType = initial;
		} catch (error) {
			toast.error(tm(apiErrorToMessage(error)));
		} finally {
			loading = false;
		}
	}

	async function save(): Promise<void> {
		if (!doc || saving || !dirty) {
			return;
		}
		saving = true;
		try {
			const next = JSON.parse(JSON.stringify(doc)) as ConfigDocument;
			next.game = {
				...(next.game ?? {}),
				client_type: clientType
			};
			if (next.connection && Object.prototype.hasOwnProperty.call(next.connection, 'client_type')) {
				delete next.connection.client_type;
			}
			const response = await apiFetch<{ config?: ConfigDocument }>('/api/config', {
				method: 'PUT',
				headers: { 'Content-Type': 'application/json' },
				body: JSON.stringify(next)
			});
			doc = response.config ?? next;
			savedClientType = clientType;
			resetScans();
			toast.success(t('Web.Settings.Game.Saved'));
			// 客户端类型切换会在空闲已连接时断开旧连接，刷新顶栏状态点
			await refreshStatus();
		} catch (error) {
			toast.error(tm(apiErrorToMessage(error)));
		} finally {
			saving = false;
		}
	}

	onMount(() => {
		void load();
	});
</script>

<Card.Root>
	<Card.Header>
		<Card.Title>{t('Settings.Game.Title')}</Card.Title>
		<Card.Description>{t('Web.Settings.Game.Description')}</Card.Description>
	</Card.Header>
	<Card.Content>
		{#if loading}
			<p class="text-sm text-muted-foreground">{t('Web.Settings.Game.Loading')}</p>
		{:else}
			<Field.FieldGroup>
				<Field.Field>
					<Field.FieldLabel>{t('Settings.Game.ClientType')}</Field.FieldLabel>
					<Select.Root type="single" bind:value={clientType}>
						<Select.Trigger class="w-full">
							<Select.Value placeholder={t('Web.Connection.SelectClientType')} />
						</Select.Trigger>
						<Select.Content>
							{#each CLIENT_TYPES as ct (ct.value)}
								<Select.Item value={ct.value} label={t(ct.labelKey)} />
							{/each}
						</Select.Content>
					</Select.Root>
					<Field.FieldDescription>
						{t('Web.Settings.Game.ClientTypeHint')}
					</Field.FieldDescription>
				</Field.Field>
			</Field.FieldGroup>
		{/if}
	</Card.Content>
	<Card.Footer class="flex-col items-stretch gap-3">
		<Button class="w-full" disabled={!dirty || saving || loading} onclick={() => void save()}>
			{#if saving}
				<Spinner data-icon="inline-start" />
				{t('Web.Settings.Game.Saving')}
			{:else}
				{t('Web.Settings.Game.Save')}
			{/if}
		</Button>
	</Card.Footer>
</Card.Root>
