import { SvelteSet } from 'svelte/reactivity';
import { getToken } from './token.js';
import { probeAuth } from './client.js';
import { refreshStatus } from './status.svelte.js';
import type { WsEventType, WsFrame } from './types.js';

export type ConnectionState =
	| 'connecting' // 首次/重连尝试进行中
	| 'online' // WS 已建立
	| 'reconnecting' // WS 断开且 daemon 可达（探针 ok），退避重试中
	| 'offline' // daemon 不可达，退避重试中
	| 'unauthorized'; // 探针 401：停退避，等门页提交新 token 后 resume()

type TypeHandler = (data: unknown) => void;
type AnyHandler = (frame: WsFrame) => void;

/** 退避参数：1s 起步 ×2、cap 15s、连上即重置、无抖动 */
const BACKOFF_BASE_MS = 1_000;
const BACKOFF_CAP_MS = 15_000;

/**
 * 应用级 WS 单例：模块级 runes class，页面直接 import。
 * 失败归因靠探针：浏览器 WS 拿不到 HTTP 状态码，onclose 后打一次
 * `/api/status`——401 转 unauthorized（停重连），否则按可达性进退避。
 */
class WsClient {
	connection = $state<ConnectionState>('connecting');

	#socket: WebSocket | null = null;
	#attempts = 0;
	#timer: ReturnType<typeof setTimeout> | null = null;
	#typeHandlers = new Map<WsEventType, Set<TypeHandler>>();
	#anyHandlers = new Set<AnyHandler>();

	/** App 启动探针通过后调用；幂等 */
	start(): void {
		if (!this.#socket && !this.#timer) {
			this.#connect();
		}
	}

	/**
	 * 门页提交 token 后调用：清空退避立即重连（也覆盖 unauthorized 停摆
	 * 与"从未 start"两种状态）
	 */
	resume(): void {
		this.#attempts = 0;
		if (this.#timer) {
			clearTimeout(this.#timer);
			this.#timer = null;
		}
		if (!this.#socket) {
			this.#connect();
		}
	}

	/** 按 type 订阅；返回退订函数 */
	on(type: WsEventType, handler: TypeHandler): () => void {
		let set = this.#typeHandlers.get(type);
		if (!set) {
			set = new SvelteSet();
			this.#typeHandlers.set(type, set);
		}
		set.add(handler);
		return () => set?.delete(handler);
	}

	/** 全量订阅（Debug 页）；返回退订函数 */
	onAny(handler: AnyHandler): () => void {
		this.#anyHandlers.add(handler);
		return () => this.#anyHandlers.delete(handler);
	}

	#wsUrl(): string {
		const proto = window.location.protocol === 'https:' ? 'wss:' : 'ws:';
		const url = new URL(`${proto}//${window.location.host}/ws/events`);
		// WS 升级带不了 Authorization 头，凭据走 ?token=（与服务端等价语义）
		const token = getToken();
		if (token) {
			url.searchParams.set('token', token);
		}
		return url.toString();
	}

	#connect(): void {
		this.connection = this.#attempts === 0 ? 'connecting' : 'reconnecting';
		let socket: WebSocket;
		try {
			socket = new WebSocket(this.#wsUrl());
		} catch {
			// URL 非法等同步失败，按断开处理走归因 + 退避
			this.#socket = null;
			void this.#onDisconnected();
			return;
		}
		this.#socket = socket;
		socket.onopen = () => {
			this.#attempts = 0;
			this.connection = 'online';
			// 快照补发（连接建立服务端不主动发初始帧，前端自拉 REST）
			void refreshStatus();
		};
		socket.onmessage = (event: MessageEvent) => {
			this.#dispatch(event.data);
		};
		socket.onclose = () => {
			this.#socket = null;
			void this.#onDisconnected();
		};
		// 归因统一在 onclose 后探针，onerror 无事可做
	}

	async #onDisconnected(): Promise<void> {
		const probe = await probeAuth();
		if (probe === 'unauthorized') {
			// token 被拒（远程 token 轮换等）：停退避，门页接管后 resume()
			this.connection = 'unauthorized';
			return;
		}
		this.connection = probe === 'ok' ? 'reconnecting' : 'offline';
		this.#scheduleReconnect();
	}

	#scheduleReconnect(): void {
		const delay = Math.min(BACKOFF_BASE_MS * 2 ** this.#attempts, BACKOFF_CAP_MS);
		this.#attempts += 1;
		this.#timer = setTimeout(() => {
			this.#timer = null;
			this.#connect();
		}, delay);
	}

	#dispatch(raw: unknown): void {
		let frame: WsFrame;
		try {
			frame = JSON.parse(String(raw)) as WsFrame;
		} catch {
			return; // 非法帧静默丢弃
		}
		if (typeof frame?.type !== 'string') {
			return;
		}
		for (const handler of this.#anyHandlers) {
			handler(frame);
		}
		const set = this.#typeHandlers.get(frame.type);
		if (set) {
			for (const handler of set) {
				handler(frame.data);
			}
		}
	}
}

export const ws = new WsClient();
