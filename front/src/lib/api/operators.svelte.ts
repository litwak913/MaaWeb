import { apiFetch, apiFetchBlob } from "./client.js";
import { apiErrorToMessage } from "./error-message.js";
import type { Operator, OperatorCatalog } from "./types.js";
import { getLocale, type Message } from "$lib/i18n/index.svelte.js";

class Operators {
	catalog = $state.raw<OperatorCatalog | null>(null);
	error = $state.raw<Message | null>(null);
	loading = $state(false);
	byId = $derived(new Map(this.catalog?.operators.map((op) => [op.id, op])));
	#request: Promise<void> | null = null;

	load(): Promise<void> {
		if (this.#request) return this.#request;
		this.loading = true;
		this.error = null;
		this.#request = apiFetch<OperatorCatalog>("/api/resources/operators", { cache: "no-store" })
			.then((catalog) => {
				this.catalog = catalog;
			})
			.catch((error) => {
				this.error = apiErrorToMessage(error);
				this.catalog = null;
			})
			.finally(() => {
				this.loading = false;
				this.#request = null;
			});
		return this.#request;
	}
}

export const operators = new Operators();

export function operatorName(op: Operator): string {
	return op.labels[getLocale()] || op.name;
}

export function matchesOperator(op: Operator, query: string): boolean {
	const term = query.trim().toLowerCase();
	return !term || [op.id, ...Object.values(op.labels)].some((s) => s.toLowerCase().includes(term));
}

// 同一快照的列表与详情共享 Blob；刷新后条目对象变化，旧快照可直接回收。
interface AvatarRequest {
	controller: AbortController;
	blob: Promise<Blob>;
	users: number;
}
const avatars = new WeakMap<Operator, AvatarRequest>();

export function acquireAvatar(op: Operator) {
	let request = avatars.get(op);
	if (!request) {
		const controller = new AbortController();
		const blob = apiFetchBlob(`/api/resources/operators/${encodeURIComponent(op.id)}/avatar`, {
			signal: controller.signal,
		});
		request = { controller, blob, users: 0 };
		avatars.set(op, request);
	}
	const shared = request;
	shared.users++;
	return {
		blob: shared.blob,
		release() {
			if (--shared.users === 0) {
				avatars.delete(op);
				shared.controller.abort();
			}
		},
	};
}
