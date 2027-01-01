import type {
	InfrastGui,
	InfrastPlanCatalog,
	InfrastPlanRow,
	InfrastPlanSummary,
	InfrastRoom,
	TaskEntry,
	TaskTypeDescriptor
} from '$lib/api/types.js';
import type { MessageKey } from '$lib/i18n/index.svelte.js';
import { FACILITY_OPTIONS, validateTaskEntry, type TaskFieldIssue } from './param-schema.js';

/** core InfrastTask::Mode：常规 0 / 自定义 10000 / 轮换 20000 */
export const MODE_NORMAL = 0;
export const MODE_CUSTOM = 10000;
export const MODE_ROTATION = 20000;

/** 展示与新建默认顺序（对齐 WPF InfrastTaskUserControlModel._normalFacilityOrder） */
export const FACILITY_ORDER: readonly string[] = FACILITY_OPTIONS.map((option) => option.value);

/** core 轮换模式固定跳过的设施（AsstInfrastDef.h rotation_skips） */
export const ROTATION_SKIPPED: ReadonlySet<string> = new Set([
	'Dorm',
	'Power',
	'Office',
	'Control',
	'Recycle'
]);

/** core 只认这 12 名菲亚梅塔恢复目标（InfrastDormTask.cpp SupportedFiammettaTargets） */
export const FIAMMETTA_TARGETS: readonly { value: string; labelKey: MessageKey }[] = [
	{ value: '清流', labelKey: 'Infrast.Fiammetta.Target.Purestream' },
	{ value: '可露希尔', labelKey: 'Infrast.Fiammetta.Target.Closure' },
	{ value: '但书', labelKey: 'Infrast.Fiammetta.Target.Proviso' },
	{ value: '巫恋', labelKey: 'Infrast.Fiammetta.Target.Shamare' },
	{ value: '龙舌兰', labelKey: 'Infrast.Fiammetta.Target.Tequila' },
	{ value: '歌蕾蒂娅', labelKey: 'Infrast.Fiammetta.Target.Gladiia' },
	{ value: '琴柳', labelKey: 'Infrast.Fiammetta.Target.Saileach' },
	{ value: '承曦格雷伊', labelKey: 'Infrast.Fiammetta.Target.Greyy2' },
	{ value: '温蒂', labelKey: 'Infrast.Fiammetta.Target.Weedy' },
	{ value: '槐琥', labelKey: 'Infrast.Fiammetta.Target.WaaiFu' },
	{ value: '至简', labelKey: 'Infrast.Fiammetta.Target.Minimalist' },
	{ value: '旅骨', labelKey: 'Infrast.Fiammetta.Target.Hbound' }
];

/** core MaxConfiguredTargets：去重后最多取前 3 个 */
export const FIAMMETTA_MAX = 3;

export const DEFAULT_FIAMMETTA_TARGETS = ['清流', '可露希尔', '但书'];

export const WEEK = [1, 2, 3, 4, 5, 6, 7];

const BOOL_DEFAULTS = {
	continue_training: false,
	dorm_notstationed_enabled: true,
	dorm_trust_enabled: true,
	reception_message_board: true,
	reception_clue_exchange: true,
	reception_send_clue: true,
	replenish: true,
	fiammetta_recovery_enabled: false,
	use_pinus_sylvestris: false,
	use_perception_information: false,
	use_worldly_plight: false,
	use_abyssal_hunter: false
} as const;

export type InfrastBoolField = keyof typeof BOOL_DEFAULTS;

/** WPF InfrastTask 初值；新建与缺字段旧条目均按此补齐，避免与 core 缺省语义混淆。 */
export const INFRAST_DEFAULTS = {
	mode: MODE_NORMAL,
	drones: 'Money',
	threshold: 0.3,
	...BOOL_DEFAULTS
} as const;

export function newInfrast(): TaskEntry {
	return {
		type: 'Infrast',
		enabled: true,
		params: {
			mode: INFRAST_DEFAULTS.mode,
			facility: [...FACILITY_ORDER],
			drones: INFRAST_DEFAULTS.drones,
			threshold: INFRAST_DEFAULTS.threshold,
			...BOOL_DEFAULTS,
			fiammetta_targets: [...DEFAULT_FIAMMETTA_TARGETS]
		}
	};
}

/** 缺字段的旧/外部 Infrast 条目按 WPF 初值补齐，避免表单回显与 core 实际缺省不一致。 */
export function ensureInfrastDefaults(entry: TaskEntry): boolean {
	if (entry.type !== 'Infrast') return false;
	const params = entry.params;
	let changed = false;
	const fill = (name: string, value: unknown): void => {
		if (!Object.prototype.hasOwnProperty.call(params, name) || params[name] === undefined) {
			params[name] = value;
			changed = true;
		}
	};
	fill('mode', INFRAST_DEFAULTS.mode);
	fill('drones', INFRAST_DEFAULTS.drones);
	fill('threshold', INFRAST_DEFAULTS.threshold);
	for (const [name, value] of Object.entries(BOOL_DEFAULTS)) fill(name, value);
	const targets = params.fiammetta_targets;
	if (targets === undefined || (Array.isArray(targets) && targets.length === 0)) {
		params.fiammetta_targets = [...DEFAULT_FIAMMETTA_TARGETS];
		changed = true;
	}
	return changed;
}

export function infrastBool(entry: TaskEntry, name: InfrastBoolField): boolean {
	const value = entry.params[name];
	return typeof value === 'boolean' ? value : BOOL_DEFAULTS[name];
}

export function infrastDrones(entry: TaskEntry): string {
	const value = entry.params.drones;
	return typeof value === 'string' ? value : INFRAST_DEFAULTS.drones;
}

export function modeOf(entry: TaskEntry): number {
	const mode = entry.params.mode;
	return typeof mode === 'number' && Number.isFinite(mode) ? mode : MODE_NORMAL;
}

/** 组合控件一次提交界面偏好与参数（gui 不发给 core；undefined 表示删除该键）。 */
export function updateInfrast(
	entry: TaskEntry,
	preferences: Partial<InfrastGui> = {},
	params: Record<string, unknown> = {}
): void {
	const infrast = { ...entry.gui?.infrast, ...preferences };
	for (const key of Object.keys(infrast) as (keyof InfrastGui)[]) {
		if (infrast[key] === undefined) delete infrast[key];
	}
	const gui: NonNullable<TaskEntry['gui']> = { ...entry.gui, infrast };
	if (!Object.keys(infrast).length) delete gui.infrast;
	if (Object.keys(gui).length) entry.gui = gui;
	else delete entry.gui;
	for (const [name, value] of Object.entries(params)) {
		if (value === undefined) delete entry.params[name];
		else entry.params[name] = value;
	}
}

// ---- 房间表 ----

function normalizeFacility(value: unknown): string[] {
	if (!Array.isArray(value)) return [];
	const rooms: string[] = [];
	for (const item of value) {
		if (typeof item === 'string' && !rooms.includes(item)) rooms.push(item);
	}
	return rooms;
}

function deriveRooms(facility: readonly string[]): InfrastRoom[] {
	const rooms: InfrastRoom[] = facility.map((room) => ({ room, enabled: true }));
	for (const room of FACILITY_ORDER) {
		if (!facility.includes(room)) rooms.push({ room, enabled: false });
	}
	return rooms;
}

/** 存量房间表必须覆盖全部已知房间，且启用投影与 params.facility 完全一致（顺序敏感）。 */
function storedConsistent(stored: readonly unknown[], facility: readonly string[]): boolean {
	const seen = new Set<string>();
	const enabled: string[] = [];
	for (const item of stored) {
		if (!item || typeof item !== 'object') return false;
		const { room, enabled: on } = item as InfrastRoom;
		if (typeof room !== 'string' || typeof on !== 'boolean' || seen.has(room)) return false;
		seen.add(room);
		if (on) enabled.push(room);
	}
	if (!FACILITY_ORDER.every((room) => seen.has(room))) return false;
	return (
		enabled.length === facility.length && enabled.every((room, index) => room === facility[index])
	);
}

/** 逻辑房间表：优先用 gui.infrast.rooms，否则由 params.facility 派生（未知设施原样保留）。 */
export function roomsFor(entry: TaskEntry): InfrastRoom[] {
	const facility = normalizeFacility(entry.params.facility);
	const stored = entry.gui?.infrast?.rooms;
	if (Array.isArray(stored) && stored.length > 0 && storedConsistent(stored, facility)) {
		return stored.map((item) => ({ room: item.room, enabled: item.enabled }));
	}
	return deriveRooms(facility);
}

/** 展示顺序：常规模式固定顺序（core 只看启用集合），其余模式用逻辑顺序。 */
export function displayRooms(entry: TaskEntry): InfrastRoom[] {
	const rooms = roomsFor(entry);
	if (modeOf(entry) !== MODE_NORMAL) return rooms;
	const known = FACILITY_ORDER.flatMap((room) => rooms.filter((item) => item.room === room));
	return [...known, ...rooms.filter((item) => !FACILITY_ORDER.includes(item.room))];
}

/** 启用房间的执行顺序（即 params.facility）。 */
export function enabledOrder(entry: TaskEntry): string[] {
	return roomsFor(entry)
		.filter((item) => item.enabled)
		.map((item) => item.room);
}

export function setRooms(entry: TaskEntry, rooms: readonly InfrastRoom[]): void {
	updateInfrast(
		entry,
		{ rooms: rooms.map((item) => ({ ...item })) },
		{ facility: rooms.filter((item) => item.enabled).map((item) => item.room) }
	);
}

export function toggleRoom(entry: TaskEntry, room: string, enabled: boolean): void {
	setRooms(
		entry,
		roomsFor(entry).map((item) => (item.room === room ? { ...item, enabled } : item))
	);
}

export function moveRoom(entry: TaskEntry, room: string, delta: -1 | 1): void {
	const rooms = roomsFor(entry);
	const index = rooms.findIndex((item) => item.room === room);
	const target = index + delta;
	if (index < 0 || target < 0 || target >= rooms.length) return;
	const next = [...rooms];
	[next[index], next[target]] = [next[target], next[index]];
	setRooms(entry, next);
}

export function setAllRooms(entry: TaskEntry, enabled: boolean): void {
	setRooms(
		entry,
		roomsFor(entry).map((item) => ({ ...item, enabled }))
	);
}

/** 原始 JSON 改了 facility 后，重建已存的房间表（未存房间表时无需处理）。 */
export function reconcileInfrastRooms(entry: TaskEntry): void {
	const stored = entry.gui?.infrast?.rooms;
	if (!Array.isArray(stored) || stored.length === 0) return;
	const facility = normalizeFacility(entry.params.facility);
	if (storedConsistent(stored, facility)) return;
	updateInfrast(entry, { rooms: deriveRooms(facility) });
}

// ---- 心情阈值（WPF 为 0–100 整数百分比，core 收小数）----

export function thresholdPercent(value: unknown): number {
	const raw = typeof value === 'number' && Number.isFinite(value) ? value : 0.3;
	// 历史手工写入的百分比（>1）按百分比解释，避免滑块直接归零。
	const percent = raw > 1 ? raw : raw * 100;
	return Math.min(100, Math.max(0, Math.round(percent)));
}

export function percentToThreshold(percent: number): number {
	return Math.min(100, Math.max(0, Math.round(percent))) / 100;
}

// ---- 菲亚梅塔目标 ----

export function fiammettaTargets(entry: TaskEntry): string[] {
	const value = entry.params.fiammetta_targets;
	if (!Array.isArray(value)) return [...DEFAULT_FIAMMETTA_TARGETS];
	const names = normalizeFiammetta(
		value.filter((item): item is string => typeof item === 'string')
	);
	return names.length ? names : [...DEFAULT_FIAMMETTA_TARGETS];
}

/** WPF 三个目标槽位（第一槽必选，后两槽可为 None）。 */
export function fiammettaSlots(entry: TaskEntry): [string, string, string] {
	const targets = fiammettaTargets(entry).slice(0, FIAMMETTA_MAX);
	return [targets[0] ?? '', targets[1] ?? '', targets[2] ?? ''];
}

export function normalizeFiammetta(values: readonly string[]): string[] {
	const names: string[] = [];
	for (const raw of values) {
		const name = raw.trim();
		if (name && !names.includes(name)) names.push(name);
	}
	return names.slice(0, FIAMMETTA_MAX);
}

export function setFiammettaTargets(entry: TaskEntry, values: readonly string[]): void {
	const normalized = normalizeFiammetta(values);
	updateInfrast(entry, {}, {
		fiammetta_targets: normalized.length ? normalized : [...DEFAULT_FIAMMETTA_TARGETS]
	});
}

export function setFiammettaTarget(entry: TaskEntry, slot: 0 | 1 | 2, value: string): void {
	const next = fiammettaSlots(entry);
	next[slot] = value;
	if (slot === 0 && !next[0].trim()) return;
	setFiammettaTargets(entry, next);
}

// ---- 自定义方案 ----

export function planId(entry: TaskEntry): string {
	const value = entry.params.filename;
	return typeof value === 'string' ? value : '';
}

export function planAuto(entry: TaskEntry): boolean {
	return entry.gui?.infrast?.plan_auto === true;
}

export function hasPeriod(summary: InfrastPlanSummary): boolean {
	return summary.plans.some((plan) => plan.period.length > 0);
}

/** 部分计划有时间段、部分没有时提示 WPF 的同名告警。 */
export function hasMixedPeriod(summary: InfrastPlanSummary): boolean {
	return hasPeriod(summary) && summary.plans.some((plan) => plan.period.length === 0);
}

function parseHhmm(text: string): number | null {
	const match = /^(\d{1,2}):(\d{2})$/.exec(text);
	if (!match) return null;
	const hours = Number(match[1]);
	const minutes = Number(match[2]);
	if (hours > 23 || minutes > 59) return null;
	return hours * 60 + minutes;
}

/** 当前时间命中的计划下标（WPF：p[0] <= now <= p[1]）；无命中返回 null。 */
export function matchingPlanIndex(summary: InfrastPlanSummary, now: Date): number | null {
	const current = now.getHours() * 60 + now.getMinutes();
	for (const plan of summary.plans) {
		for (const [start, end] of plan.period) {
			const from = parseHhmm(start);
			const to = parseHhmm(end);
			if (from === null || to === null) continue;
			if (from <= current && current <= to) return plan.index;
		}
	}
	return null;
}

/** 时间轮换解析：命中当前时间段，否则回落首项（对齐 WPF PlanSelect = -1 的序列化）。 */
export function resolvePlanIndex(summary: InfrastPlanSummary, now: Date): number {
	return matchingPlanIndex(summary, now) ?? summary.plans[0]?.index ?? 0;
}

export function planDisplayName(plan: InfrastPlanRow): string {
	const name = plan.name?.trim();
	return name ? name : `Plan ${String.fromCharCode(65 + (plan.index % 26))}`;
}

/** 换方案文件：任一计划带时间段则默认时间轮换，否则固定首项。 */
export function selectPlanFile(
	entry: TaskEntry,
	id: string,
	summary: InfrastPlanSummary | undefined,
	now: Date
): void {
	const auto = summary ? hasPeriod(summary) : false;
	const index = summary ? (auto ? resolvePlanIndex(summary, now) : 0) : 0;
	updateInfrast(entry, { plan_auto: auto || undefined }, { filename: id, plan_index: index });
}

export function selectPlan(
	entry: TaskEntry,
	selection: 'auto' | number,
	summary: InfrastPlanSummary,
	now: Date
): void {
	if (selection === 'auto') {
		updateInfrast(entry, { plan_auto: true }, { plan_index: resolvePlanIndex(summary, now) });
		return;
	}
	updateInfrast(entry, { plan_auto: undefined }, { plan_index: selection });
}

/**
 * 保存/启动前把「按时间段自动」解析为具体下标（daemon 只接受 0..n-1）。
 * 返回是否有条目被改写（改写即产生 dirty，由调用方照常保存）。
 */
export function resolveAutoPlans(
	queue: readonly TaskEntry[],
	catalog: InfrastPlanCatalog | null,
	now: Date
): boolean {
	if (!catalog?.available) return false;
	let changed = false;
	for (const entry of queue) {
		if (entry.type !== 'Infrast' || modeOf(entry) !== MODE_CUSTOM || !planAuto(entry)) continue;
		const summary = catalog.plans.find((plan) => plan.id === planId(entry));
		if (!summary) continue;
		const index = resolvePlanIndex(summary, now);
		if (entry.params.plan_index !== index) {
			entry.params.plan_index = index;
			changed = true;
		}
	}
	return changed;
}

/** 自定义模式的方案校验（目录不可用时交给 daemon 兜底）。 */
export function infrastIssues(
	entry: TaskEntry,
	catalog: InfrastPlanCatalog | null
): TaskFieldIssue[] {
	if (entry.type !== 'Infrast' || modeOf(entry) !== MODE_CUSTOM) return [];
	const filename = entry.params.filename;
	if (filename === undefined || filename === '') {
		return [{ field: 'filename', reason: 'Web.Error.TaskReason.MissingField' }];
	}
	if (typeof filename !== 'string') {
		return [{ field: 'filename', reason: 'Web.Error.TaskReason.InvalidType' }];
	}
	if (!catalog?.available) return [];
	const summary = catalog.plans.find((plan) => plan.id === filename);
	if (!summary) return [{ field: 'filename', reason: 'Web.Error.TaskReason.InfrastPlanNotFound' }];
	const index = entry.params.plan_index === undefined ? 0 : entry.params.plan_index;
	if (typeof index !== 'number' || !Number.isInteger(index)) {
		return [{ field: 'plan_index', reason: 'Web.Error.TaskReason.InvalidType' }];
	}
	if (index < 0 || index >= summary.plan_count) {
		return [{ field: 'plan_index', reason: 'Web.Error.TaskReason.InfrastPlanIndexOutOfRange' }];
	}
	return [];
}

/** descriptor 校验 + 基建方案校验合并（同字段保留 descriptor 的先验结果）。 */
export function validateInfrastEntry(
	descriptor: TaskTypeDescriptor,
	entry: TaskEntry,
	catalog: InfrastPlanCatalog | null
): TaskFieldIssue[] {
	const issues = validateTaskEntry(descriptor, entry.params);
	for (const issue of infrastIssues(entry, catalog)) {
		if (!issues.some((existing) => existing.field === issue.field)) issues.push(issue);
	}
	return issues;
}
