import { tasksSession } from '$lib/api/tasks.svelte.js';
import { taskTypeLabel } from './task-entry.js';

/** 历史日志只取链对应的类型标签，不随队列重排或重命名变化。 */
export function formatChainName(type: string): string {
	return taskTypeLabel(type, tasksSession.descriptorFor(type));
}

/** 日志/汇总用时展示：ms → 紧凑可读文本 */
export function formatDuration(ms: number): string {
	if (!Number.isFinite(ms) || ms <= 0) {
		return '0 ms';
	}
	if (ms < 1000) {
		return `${Math.round(ms)} ms`;
	}
	const totalSeconds = ms / 1000;
	if (totalSeconds < 60) {
		return `${totalSeconds < 10 ? totalSeconds.toFixed(1) : Math.round(totalSeconds)} s`;
	}
	const totalMinutes = Math.floor(totalSeconds / 60);
	if (totalMinutes < 60) {
		const seconds = Math.floor(totalSeconds % 60);
		return `${totalMinutes}m ${String(seconds).padStart(2, '0')}s`;
	}
	const hours = Math.floor(totalMinutes / 60);
	const minutes = totalMinutes % 60;
	return `${hours}h ${String(minutes).padStart(2, '0')}m`;
}
