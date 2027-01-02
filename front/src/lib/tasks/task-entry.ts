import { t, type MessageKey } from '$lib/i18n/index.svelte.js';
import type { TaskEntry, TaskTypeDescriptor } from '$lib/api/types.js';

/** 用于复制或导入的深拷贝，保留偏好和未知字段，剥离本任务的执行记录。 */
export function clearTaskRecords(entry: TaskEntry): void {
	const key = entry.type === 'Mall' ? 'mall' : entry.type === 'Award' ? 'award' : undefined;
	if (!key || !entry.gui) return;
	const prefs = entry.gui[key];
	if (!prefs || !('records' in prefs)) return;
	delete prefs.records;
	if (!Object.keys(prefs).length) delete entry.gui[key];
	if (!Object.keys(entry.gui).length) delete entry.gui;
}

/** 类型标签（描述符缺席时回退原始 type） */
export function taskTypeLabel(type: string, descriptor: TaskTypeDescriptor | undefined): string {
	if (!descriptor) {
		return type;
	}
	return t(descriptor.label_key as MessageKey);
}

/** 自定义名（trim 后非空才视为已设置） */
export function customTaskName(entry: TaskEntry): string | null {
	if (typeof entry.name !== 'string') {
		return null;
	}
	const name = entry.name.trim();
	return name.length > 0 ? name : null;
}

/** 队列显示名：自定义名优先，无名称回退类型标签（对齐 WPF NameOrTaskType） */
export function taskEntryDisplayName(
	entry: TaskEntry,
	descriptor: TaskTypeDescriptor | undefined
): string {
	return customTaskName(entry) ?? taskTypeLabel(entry.type, descriptor);
}

/** 与后端一致的名称规范化：去 CR/LF 并 trim */
export function normalizeTaskName(raw: string): string {
	return raw.replace(/[\r\n]+/g, '').trim();
}

/**
 * 复制默认名：`原名 (2)` 起步，取最小未占用序号；
 * 源名已有 ` (N)` 时从 N+1 继续，避免叠出 `(2) (2)`。
 */
export function nextCopyName(
	sourceDisplayName: string,
	existingDisplayNames: readonly string[]
): string {
	const source = sourceDisplayName.trim();
	const suffix = /^(.*) \((\d+)\)$/.exec(source);
	const parsed = suffix ? Number(suffix[2]) : 0;
	const hasSuffix = suffix !== null && parsed >= 2 && suffix[1].trim().length > 0;
	const root = hasSuffix ? suffix[1].trim() : source;
	let next = hasSuffix ? parsed + 1 : 2;
	const taken = new Set(existingDisplayNames.map((name) => name.trim()));
	while (taken.has(`${root} (${next})`)) {
		next += 1;
	}
	return `${root} (${next})`;
}
