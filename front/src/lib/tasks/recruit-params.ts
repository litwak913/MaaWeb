import type { RecruitGui, TaskEntry } from '$lib/api/types.js';

export const RESERVE = 'level3_recruitment_permit_reserve';
export type TagField = 'first_tags' | 'preserve_tags';
export type RecruitOption = TagField | typeof RESERVE;
const ROBOT = '支援机械';

/** 仅新建使用 WPF 初值；读取历史任务时沿用 core 的缺省行为。 */
export function newRecruit(): TaskEntry {
	return {
		type: 'Recruit',
		enabled: true,
		params: {
			select: [4],
			confirm: [3, 4],
			times: 4,
			refresh: true,
			force_refresh: true,
			set_time: true,
			expedite: false,
			first_tags: [],
			preserve_tags: [],
			extra_tags_mode: 0,
			[RESERVE]: 0,
			recruitment_time: { '3': 540, '4': 540, '5': 540, '6': 540 }
		},
		gui: { recruit: { disabled_preserve_tags: [ROBOT] } }
	};
}

export function levels(value: unknown): number[] {
	return Array.isArray(value) ? value.filter((v) => typeof v === 'number') : [];
}

/** 只改当前星级，保留旧配置的其他 select / confirm 差异和特殊值。 */
export function toggleLevel(entry: TaskEntry, level: number, checked: boolean): TaskEntry {
	const params = { ...entry.params };
	for (const key of ['select', 'confirm']) {
		const next = levels(params[key]).filter((v) => v !== level);
		if (checked && (key === 'confirm' || level !== 3)) next.push(level);
		params[key] = next.sort((a, b) => a - b);
	}
	return { ...entry, params };
}

export function selectedTags(params: TaskEntry['params'], key: TagField): string[] {
	const value = params[key];
	if (key === 'preserve_tags' && value === undefined && params.skip_robot === true) {
		return [ROBOT];
	}
	return Array.isArray(value) ? value.filter((v) => typeof v === 'string') : [];
}

export function normalizedTags(values: string[]): string[] {
	return [...new Set(values.map((tag) => tag.trim()).filter(Boolean))];
}

export function optionEnabled(entry: TaskEntry, key: RecruitOption): boolean {
	if (key === RESERVE) return Number(entry.params[key]) > 0;
	if (selectedTags(entry.params, key).length) return true;
	if (entry.gui?.recruit?.[`disabled_${key}`] !== undefined) return false;
	// 显式空列表也可以是开启但尚未选择；缺席时保留标签默认关闭。
	return key === 'first_tags' || entry.params[key] !== undefined;
}

function withCache(entry: TaskEntry, cache: RecruitGui): TaskEntry {
	const next = { ...entry };
	const gui = { ...entry.gui };
	if (Object.keys(cache).length) gui.recruit = cache;
	else delete gui.recruit;
	if (Object.keys(gui).length) next.gui = gui;
	else delete next.gui;
	return next;
}

export function toggleOption(entry: TaskEntry, key: RecruitOption, enabled: boolean): TaskEntry {
	const params = { ...entry.params };
	const cache = { ...entry.gui?.recruit };
	if (key === RESERVE) {
		if (enabled) {
			params[key] = cache.disabled_level3_recruitment_permit_reserve ?? 8;
			delete cache.disabled_level3_recruitment_permit_reserve;
		} else {
			cache.disabled_level3_recruitment_permit_reserve = Math.min(999, Number(params[key]));
			params[key] = 0;
		}
	} else {
		const saved = `disabled_${key}` as const;
		if (enabled) {
			params[key] = cache[saved] ?? (key === 'preserve_tags' ? [ROBOT] : []);
			delete cache[saved];
		} else {
			cache[saved] = selectedTags(params, key);
			params[key] = [];
		}
		if (key === 'preserve_tags') delete params.skip_robot;
	}
	return withCache({ ...entry, params }, cache);
}

/** 原始 JSON 的生效值优先；无关字段的编辑不改变缓存。 */
export function reconcileRecruitCache(entry: TaskEntry): TaskEntry {
	if (!entry.gui?.recruit) return entry;
	const cache = { ...entry.gui.recruit };
	for (const key of ['first_tags', 'preserve_tags'] as const) {
		if (selectedTags(entry.params, key).length) delete cache[`disabled_${key}`];
	}
	if (Number(entry.params[RESERVE]) > 0) delete cache.disabled_level3_recruitment_permit_reserve;
	return withCache(entry, cache);
}
