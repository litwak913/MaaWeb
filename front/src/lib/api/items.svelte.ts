import { scans } from './recognition.svelte.js';
import { apiFetch } from './client.js';
import { apiErrorToMessage } from './error-message.js';
import type { ItemCatalog, ResourceItem } from './types.js';
import { getLocale, t, type Message, type MessageKey } from '$lib/i18n/index.svelte.js';

const categories: Record<string, MessageKey> = {
	MATERIAL: 'Web.Items.Material',
	NORMAL: 'Web.Items.Normal',
	CONSUME: 'Web.Items.Consume',
	MEMENTO: 'Web.Items.Memento',
	NONE: 'Web.Items.Other'
};

export function itemCategory(value: string) {
	return categories[value] ? t(categories[value]) : value;
}

export function itemQuantity(count: number | null) {
	return count === null ? '—' : count.toLocaleString(getLocale());
}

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
	get depot() {
		return scans.Depot.snapshot;
	}
	get depotError() {
		return scans.Depot.error;
	}
	error = $state.raw<Message | null>(null);
	loading = $state(false);
	byId = $derived(new Map(this.catalog?.items.map((item) => [item.id, item])));
	#catalogRequest = 0;

	load() {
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

	loadDepot() {
		return scans.Depot.load();
	}

	count(id: string): number | null {
		if (!this.depot?.available || this.catalog?.client_type !== this.depot.client_type) return null;
		return Object.hasOwn(this.depot.items, id) ? this.depot.items[id] : 0;
	}
}

export const items = new Items();
