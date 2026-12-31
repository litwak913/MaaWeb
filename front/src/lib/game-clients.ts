import { t, type MessageKey } from '$lib/i18n/index.svelte.js';

export const CLIENT_TYPES = [
	{ value: 'Official', labelKey: 'Settings.Game.ClientType.Official' },
	{ value: 'Bilibili', labelKey: 'Settings.Game.ClientType.Bilibili' },
	{ value: 'YoStarEN', labelKey: 'Settings.Game.ClientType.YoStarEN' },
	{ value: 'YoStarJP', labelKey: 'Settings.Game.ClientType.YoStarJP' },
	{ value: 'YoStarKR', labelKey: 'Settings.Game.ClientType.YoStarKR' },
	{ value: 'txwy', labelKey: 'Settings.Game.ClientType.Txwy' }
] as const satisfies readonly { value: string; labelKey: MessageKey }[];

export function gameClientName(value: string) {
	const client = CLIENT_TYPES.find((entry) => entry.value === value);
	return client ? t(client.labelKey) : value;
}
