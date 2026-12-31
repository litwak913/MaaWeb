import { apiFetch } from './client.js';
import type { StageCatalog, StageRow } from './types.js';
import { items } from './items.svelte.js';

class Stages {
	catalog = $state.raw<StageCatalog | null>(null);
	loading = $state(false);
	failed = $state(false);
	#request = 0;

	async load() {
		const id = ++this.#request;
		this.loading = true;
		try {
			const catalog = await apiFetch<StageCatalog>('/api/resources/stages', { cache: 'no-store' });
			if (id !== this.#request) return;
			this.catalog = catalog;
			this.failed = false;
			if (items.catalog?.client_type !== catalog.client_type) void items.loadCatalog();
			if (items.depot?.client_type !== catalog.client_type) void items.loadDepot();
		} catch {
			if (id === this.#request) {
				this.catalog = null;
				this.failed = true;
			}
		} finally {
			if (id === this.#request) this.loading = false;
		}
	}

	// 与 daemon 的 open_stage 一致，手输活动关仅在已知开放窗口内可选。
	match(value: string): StageRow | undefined {
		const code = value.toUpperCase();
		const rows = this.catalog?.stages ?? [];
		const exact = rows.find((row) => row.value.toUpperCase() === code);
		if (exact) return exact;
		if (/^(?:(?:CE|LS)-[1-6]|(?:CA|AP|SK)-[1-5])$/.test(code))
			return rows.find((row) => row.value === code.slice(0, 2));
		const prefix =
			code.match(/^([A-Z]{2})-\d{1,2}$/)?.[1] ?? code.match(/^SSREOPEN-([A-Z]{2})$/)?.[1];
		if (!prefix) return;
		return rows.find(
			(row) =>
				row.activity_id &&
				row.status === 'open' &&
				(row.value.toUpperCase().startsWith(prefix + '-') ||
					row.value.toUpperCase() === 'SSREOPEN-' + prefix)
		);
	}
}

export const stages = new Stages();
