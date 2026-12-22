import { apiFetch } from "./client.js";
import type { StatusSnapshot } from "./types.js";

let snapshot = $state<StatusSnapshot | null>(null);

/** 当前状态快照；模板内调用保持响应性（$state 穿透函数读取） */
export function getStatus(): StatusSnapshot | null {
	return snapshot;
}

/**
 * REST 快照补发（001 事件流：状态类事件当前值靠客户端重连后自拉）。WS 每次
 * 连上都会调；M2 加 connection 状态时在此扩展，不另起框架。
 */
export async function refreshStatus(): Promise<StatusSnapshot | null> {
	try {
		snapshot = await apiFetch<StatusSnapshot>("/api/status");
	} catch {
		// 拉取失败不区分归因（探针已另行处理 401），快照置空表示未知
		snapshot = null;
	}
	return snapshot;
}
