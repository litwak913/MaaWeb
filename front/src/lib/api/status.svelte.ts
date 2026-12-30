import { apiFetch } from './client.js';
import type { StatusSnapshot } from './types.js';

let snapshot = $state<StatusSnapshot | null>(null);

/** 当前状态快照；模板内调用保持响应性（$state 穿透函数读取） */
export function getStatus(): StatusSnapshot | null {
	return snapshot;
}

/** 每次 WS 连接建立后通过 REST 刷新状态快照。 */
export async function refreshStatus(): Promise<StatusSnapshot | null> {
	try {
		snapshot = await apiFetch<StatusSnapshot>('/api/status');
	} catch {
		// 拉取失败不区分归因（探针已另行处理 401），快照置空表示未知
		snapshot = null;
	}
	return snapshot;
}
