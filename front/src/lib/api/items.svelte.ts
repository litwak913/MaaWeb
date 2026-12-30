import { apiFetch } from './client.js';
import { apiErrorToMessage } from './error-message.js';
import type { DepotEvent, DepotSnapshot, ItemCatalog, ResourceItem } from './types.js';
import { getLocale, type Message } from '$lib/i18n/index.svelte.js';

export function itemName(item: ResourceItem): string {
	return item.labels[getLocale()] || item.name;
}

export function matchesItem(item: ResourceItem, query: string): boolean {
	const term = query.trim().toLowerCase();
	return (
		!term || [item.id, ...Object.values(item.labels)].some((s) => s.toLowerCase().includes(term))
	);
}

class Items {
	catalog = $state.raw<ItemCatalog | null>(null);
	depot = $state.raw<DepotSnapshot | null>(null);
	event = $state.raw<DepotEvent | null>(null);
	error = $state.raw<Message | null>(null);
	depotError = $state.raw<Message | null>(null);
	loading = $state(false);
	byId = $derived(new Map(this.catalog?.items.map((item) => [item.id, item])));
	#depotRequest = 0;
	#catalogRequest = 0;

	load() {
		this.event = null;
		void this.loadDepot();
		return this.loadCatalog();
	}

	// 日志详情只需要目录，不刷新仓库或清除识别进度。
	async loadCatalog() {
		const request = ++this.#catalogRequest;
		this.loading = true;
		this.error = null;
		try {
			const result = await apiFetch<ItemCatalog>('/api/resources/items', { cache: 'no-store' });
			if (request === this.#catalogRequest) this.catalog = result;
		} catch (error) {
			if (request !== this.#catalogRequest) return;
			this.catalog = null;
			this.error = apiErrorToMessage(error);
		} finally {
			if (request === this.#catalogRequest) this.loading = false;
		}
	}

	async loadDepot() {
		const request = ++this.#depotRequest;
		this.depotError = null;
		try {
			const result = await apiFetch<DepotSnapshot>('/api/depot', { cache: 'no-store' });
			if (request === this.#depotRequest) this.depot = result;
		} catch (error) {
			if (request !== this.#depotRequest) return;
			this.depot = null;
			this.depotError = apiErrorToMessage(error);
		}
	}

	count(id: string): number | null {
		if (!this.depot?.available || this.catalog?.client_type !== this.depot.client_type) return null;
		return Object.hasOwn(this.depot.items, id) ? this.depot.items[id] : 0;
	}
}

export const items = new Items();
