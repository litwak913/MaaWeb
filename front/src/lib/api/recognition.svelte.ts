import { untrack } from 'svelte';
import type { Message } from '$lib/i18n/index.svelte.js';
import { apiFetch } from './client.js';
import { apiErrorToMessage } from './error-message.js';
import { ws } from './ws.svelte.js';
import type {
	DepotSnapshot,
	OperBoxSnapshot,
	RecruitSnapshot,
	RecognitionEvent,
	TaskChainPayload
} from './types.js';

class Scan<T extends { client_type: string }> {
	snapshot = $state.raw<T | null>(null);
	event = $state.raw<RecognitionEvent | null>(null);
	error = $state.raw<Message | null>(null);
	#request = 0;
	#taskId: number | null = null;

	constructor(readonly name: 'recruit' | 'operbox' | 'depot') {}

	async load() {
		const request = ++this.#request;
		this.error = null;
		try {
			const snapshot = await apiFetch<T>(`/api/${this.name}`, { cache: 'no-store' });
			if (request !== this.#request) return;
			this.snapshot = snapshot;
			if (this.event?.client_type !== snapshot.client_type) this.event = null;
		} catch (error) {
			if (request !== this.#request) return;
			this.error = apiErrorToMessage(error);
			this.snapshot = null;
		}
	}

	reset() {
		this.begin(null);
		this.snapshot = null;
		if (this.#request) void this.load();
	}

	begin(id: number | null) {
		this.#taskId = id;
		this.event = null;
	}

	update(event: RecognitionEvent) {
		// 快照写入可能落后于下一轮开链，仍需刷新上次成功结果。
		if (event.state === 'saved' && this.#request) void this.load();
		if (this.#taskId !== null && event.task_id !== this.#taskId) return;
		if (this.snapshot && event.client_type !== this.snapshot.client_type) return;
		this.event = event;
	}
}

export const scans = {
	Recruit: new Scan<RecruitSnapshot>('recruit'),
	OperBox: new Scan<OperBoxSnapshot>('operbox'),
	Depot: new Scan<DepotSnapshot>('depot')
};

export function resetScans() {
	for (const scan of Object.values(scans)) scan.reset();
}

// 应用级订阅。各页面首次访问时按需加载，离页后继续接收结果。
export function initScans() {
	for (const scan of Object.values(scans)) {
		ws.on(scan.name, (data) => scan.update(data as RecognitionEvent));
	}
	ws.on('task_chain', (data) => {
		const { action, task_chain, task_id, run_source } = data as TaskChainPayload;
		if (action !== 'start') return;
		if (
			task_chain === 'Depot' ||
			task_chain === 'OperBox' ||
			(task_chain === 'Recruit' && run_source === 'tool')
		)
			scans[task_chain].begin(task_id);
	});
	$effect(() => {
		if (ws.connection === 'online') untrack(resetScans);
	});
}
