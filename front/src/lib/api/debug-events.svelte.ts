import { untrack } from "svelte";
import { ws } from "./ws.svelte.js";
import type { WsEventType, WsFrame } from "./types.js";

/** 环形缓冲上限（Q8）：1s 心跳下足够；虚拟滚动留 M3 日志页 */
const BUFFER_LIMIT = 200;

export interface DebugEvent {
	id: number;
	type: WsEventType;
	data: unknown;
	at: Date;
}

/**
 * 应用级 Debug 事件缓冲：在 App 启动时开始收集，页面切换不丢历史。
 * 只有 WS 真正从非 online 进入 online（重连）时才清空。
 */
class DebugEventStore {
	events = $state<DebugEvent[]>([]);
	heartbeatCount = $state(0);

	#nextId = 0;
	#started = false;
	#wasOnline = ws.connection === "online";

	start(): void {
		if (this.#started) {
			return;
		}
		this.#started = true;
		ws.onAny((frame) => this.#record(frame));

		$effect.root(() => {
			$effect(() => {
				const online = ws.connection === "online";
				const entered = online && !this.#wasOnline;
				this.#wasOnline = online;
				if (entered) {
					// 清理不能追踪 buffer/heartbeatCount，否则每次推送都会重跑并清空
					untrack(() => this.#reset());
				}
			});
		});
	}

	clear(): void {
		this.events.splice(0, this.events.length);
	}

	#record(frame: WsFrame): void {
		if (frame.type === "heartbeat") {
			this.heartbeatCount += 1;
		}
		this.events.push({
			id: this.#nextId++,
			type: frame.type,
			data: frame.data,
			at: new Date(),
		});
		if (this.events.length > BUFFER_LIMIT) {
			this.events.splice(0, this.events.length - BUFFER_LIMIT);
		}
	}

	#reset(): void {
		this.events.splice(0, this.events.length);
		this.heartbeatCount = 0;
	}
}

export const debugEvents = new DebugEventStore();
