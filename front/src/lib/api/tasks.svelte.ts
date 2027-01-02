import { untrack } from 'svelte';
import { SvelteSet } from 'svelte/reactivity';
import { toast } from 'svelte-sonner';
import { apiFetch, ApiError } from './client.js';
import { apiCodeToMessage, apiErrorToMessage } from './error-message.js';
import { infrastPlans } from './infrast-plans.svelte.js';
import { ws } from './ws.svelte.js';
import { refreshStatus } from './status.svelte.js';
import { tm, t, type Message } from '$lib/i18n/index.svelte.js';
import { fieldLabelKey, validateTaskEntry } from '$lib/tasks/param-schema.js';
import {
	ensureInfrastDefaults,
	newInfrast,
	reconcileInfrastRooms,
	updateInfrast,
	validateInfrastEntry
} from '$lib/tasks/infrast-params.js';
import { newRecruit, reconcileRecruitCache } from '$lib/tasks/recruit-params.js';
import { getParamDraftError } from '$lib/tasks/param-form-status.svelte.js';
import {
	clearTaskRecords,
	nextCopyName,
	normalizeTaskName,
	taskEntryDisplayName
} from '$lib/tasks/task-entry.js';
import type {
	ActiveTaskStatus,
	CompletedChainSummary,
	CompletedPayload,
	CopilotStartRequest,
	CopilotTaskType,
	EntryRunStatus,
	RecognitionType,
	PutTasksResponse,
	StartAccepted,
	StartFailedPayload,
	StatusSnapshot,
	StopAccepted,
	TaskChainPayload,
	TaskEntry,
	TaskTypeDescriptor,
	TaskTypesResponse,
	TasksResponse,
	UnknownTaskEntry
} from './types.js';

/** 链级进度状态（task_chain 帧推导；completed 汇总回填最终值） */
export interface RunChainState {
	task_id: number;
	task_chain: string;
	status: 'running' | 'completed' | 'error' | 'stopped';
	duration_ms?: number;
	error_kind?: string;
}

export function isCopilotChain(chain: unknown): chain is CopilotTaskType {
	return chain === 'Copilot' || chain === 'SSSCopilot' || chain === 'ParadoxCopilot';
}

interface CopilotRun {
	status: 'pending' | 'running' | 'completed' | 'error' | 'stopped' | 'unknown';
	taskId?: number;
	duration?: number;
	error?: Message;
	errorCode?: string;
}

/**
 * 「添加任务」菜单可加类型：对齐 MaaWpfGui TaskQueueViewModel.TaskTypeList 的发布可见项
 * （排除 debug-only 的 Custom），并取其后端任务注册表支持的子集。
 * 卫戍协议 / 生息演算 / 仓库识别 / 干员识别 / 自动战斗等在原版 WPF 属工具箱或其它页面，
 * 不进入长草队列添加菜单；已在配置中的此类条目仍可展示、排序与编辑参数。
 * 注意：原版 TaskTypeList 中的 UserDataUpdate / DepotMaintain 依赖 WPF 侧胶水，
 * MaaWeb 后端注册表未登记，故不在此列。
 */
export const ADDABLE_TASK_TYPES = [
	'StartUp',
	'Fight',
	'Infrast',
	'Recruit',
	'Mall',
	'Award',
	'OperProgress',
	'Roguelike',
	'SwitchTheme'
] as const;

/** 运行中状态轮询间隔（running 期间 3s 拉 status 补 active_tasks/current_chain） */
const STATUS_POLL_MS = 3_000;

function cloneJson<T>(value: T): T {
	return JSON.parse(JSON.stringify(value)) as T;
}

function cloneQueue(queue: readonly TaskEntry[]): TaskEntry[] {
	return cloneJson([...queue]);
}

/** JSON 值结构相等（对象键序无关；dirty 用 queue 与基线对比） */
function jsonEqual(a: unknown, b: unknown): boolean {
	if (Object.is(a, b)) {
		return true;
	}
	if (typeof a === 'number' && typeof b === 'number' && Number.isNaN(a) && Number.isNaN(b)) {
		return true;
	}
	if (Array.isArray(a) || Array.isArray(b)) {
		if (!Array.isArray(a) || !Array.isArray(b) || a.length !== b.length) {
			return false;
		}
		for (let i = 0; i < a.length; i += 1) {
			if (!jsonEqual(a[i], b[i])) {
				return false;
			}
		}
		return true;
	}
	if (a !== null && b !== null && typeof a === 'object' && typeof b === 'object') {
		const left = a as Record<string, unknown>;
		const right = b as Record<string, unknown>;
		const leftKeys = Object.keys(left);
		const rightKeys = Object.keys(right);
		if (leftKeys.length !== rightKeys.length) {
			return false;
		}
		for (const key of leftKeys) {
			if (!Object.prototype.hasOwnProperty.call(right, key)) {
				return false;
			}
			if (!jsonEqual(left[key], right[key])) {
				return false;
			}
		}
		return true;
	}
	return false;
}

function chainStatus(value: unknown): RunChainState['status'] {
	if (value === 'error' || value === 'stopped' || value === 'running') {
		return value;
	}
	return 'completed';
}

function entryStatusFromActive(value: unknown): EntryRunStatus | null {
	if (
		value === 'pending' ||
		value === 'running' ||
		value === 'completed' ||
		value === 'error' ||
		value === 'stopped'
	) {
		return value;
	}
	return null;
}

function isTerminalEntryStatus(status: EntryRunStatus | undefined): boolean {
	return status === 'completed' || status === 'error';
}

/**
 * 任务队列会话单例：描述符缓存、队列读写、显式保存、开始/停止、
 * WS 运行态（task_chain/completed）与 running 期间 status 轮询。
 * 模块级常驻 WS 订阅——页面切换不丢运行态；重连后按 REST 快照自拉对齐。
 */
class TasksSession {
	descriptors = $state<TaskTypeDescriptor[]>([]);
	descriptorsLoaded = $state(false);
	queue = $state<TaskEntry[]>([]);
	// 跟随条目对象移动，不随 JSON、复制或重新加载传播。
	stoneOnce = new SvelteSet<TaskEntry>();
	/** 加急许可仅本轮生效：会话级一次性开关，不写入 params（对齐上游 UseExpedited）。 */
	expediteOnce = new SvelteSet<TaskEntry>();
	loaded = $state(false);
	/**
	 * daemon 未登记的任务类型（GET/PUT /api/tasks 的 unknown_entries 去重）。
	 * 此类条目原样保留、可展示与移除，但不可编辑参数、不可执行。
	 */
	unsupportedTypes = $state<string[]>([]);
	/** 当前选中条目下标（master-detail 选择源；模块单例保证切路由不丢） */
	selectedIndex = $state<number | null>(null);

	saving = $state(false);
	starting = $state(false);
	/** Stop 已发起/已受理，等待 running 收敛为 false */
	stopping = $state(false);
	/** 断开连接请求进行中 */
	disconnecting = $state(false);

	/** 保存撞 409 task_structure_locked：Alert 提示 + 已强制重拉队列 */
	structureConflict = $state(false);
	/** 启动撞 not_connected：引导用户前往连接设置 */
	connectionRequired = $state(false);

	running = $state(false);
	toolRun = $state(false);
	toolType = $state<string | null>(null);
	#runRevision = 0;
	copilotRun = $state<CopilotRun | null>(null);

	get copilotActive(): boolean {
		return this.toolRun && isCopilotChain(this.toolType);
	}
	/** 自动连接→启动进行中（/api/start 202 connecting；可取消） */
	linking = $state(false);
	/** 当前链（WS task_chain / status 轮询同步；空闲为 null） */
	currentChain = $state<string | null>(null);
	activeTasks = $state<ActiveTaskStatus[]>([]);
	chains = $state<RunChainState[]>([]);
	/** 最近一次自然完成的汇总（Stop 路径没有，保持 null） */
	summary = $state<CompletedPayload | null>(null);
	/** 条目级运行状态（与 queue 下标对齐；运行结束保留到下一次 Start 或重新加载） */
	entryStatuses = $state<EntryRunStatus[]>([]);

	/** 保存基线：dirty = 当前 queue 与基线任意结构/enabled/params 差异 */
	#baseline = $state<TaskEntry[]>([]);
	// 按队列对象跟踪原下标，重排时随条目移动。新建和复制条目没有来源。
	#sourceIndices = new WeakMap<TaskEntry, number>();
	#typesPromise: Promise<void> | null = null;
	#queuePromise: Promise<boolean> | null = null;
	#initialized = false;
	#wasOnline = false;
	#runLive = false;
	#pollTimer: ReturnType<typeof setInterval> | null = null;
	#pollInFlight = false;
	#statusSyncPromise: Promise<void> | null = null;
	/** 当前轮 task_id ↔ 配置队列原下标（来自 active_tasks，含顺序兜底） */
	#taskIdToIndex = new Map<number, number>();
	/** 当前轮选区（null = 全部启用条目） */
	#runIndices: Set<number> | null = null;
	/** start_failed 早于 POST /api/start 响应到达（极快失败）时避免误置 linking */
	#startFailedBeforeAccepted = false;

	constructor() {
		ws.on('task_chain', (data) => this.#onTaskChain(data));
		ws.on('completed', (data) => this.#onCompleted(data));
		ws.on('start_failed', (data) => this.#onStartFailed(data));
	}

	#setBaseline(next: TaskEntry[]): void {
		this.queue = next;
		this.queue.forEach((entry, index) => this.#sourceIndices.set(entry, index));
		this.#baseline = cloneQueue(next);
	}

	get #structureEdited(): boolean {
		return (
			this.queue.length !== this.#baseline.length ||
			this.queue.some((entry, index) => this.#sourceIndices.get(entry) !== index)
		);
	}

	/** 即使两个条目参数相同，重排或替换也会影响各自的执行记录。 */
	get dirty(): boolean {
		return this.#structureEdited || !jsonEqual(this.queue, this.#baseline);
	}

	/** 当前选中条目（无选中或队列为空返回 null） */
	get selectedEntry(): TaskEntry | null {
		const index = this.selectedIndex;
		if (index === null) {
			return null;
		}
		return this.queue[index] ?? null;
	}

	/** 单项预览按已保存下标读取。其他参数或队列项的草稿不影响这项排班。 */
	get savedInfrastScheduleIndex(): number | null {
		const index = this.selectedIndex;
		if (index === null) return null;
		const current = this.queue[index];
		const saved = this.#baseline[index];
		if (current?.type !== 'Infrast' || saved?.type !== 'Infrast') return null;
		const a = current.gui?.infrast;
		const b = saved.gui?.infrast;
		return current.params.mode === saved.params.mode &&
			current.params.filename === saved.params.filename &&
			a?.plan_auto === b?.plan_auto &&
			a?.use_weekly_schedule === b?.use_weekly_schedule &&
			jsonEqual(a?.weekly_schedule, b?.weekly_schedule)
			? index
			: null;
	}

	/** 已有开始唤醒条目（StartUp 至多一个，前端编排约束） */
	get hasStartUp(): boolean {
		return this.queue.some((entry) => entry.type === 'StartUp');
	}

	/**
	 * 类型是否未在 daemon 注册表登记。
	 * 只依据服务端 unknown_entries，不靠「描述符缺席」猜测（描述符加载失败时全部缺席）。
	 */
	isUnsupportedType(type: string): boolean {
		return this.unsupportedTypes.includes(type);
	}

	isUnsupportedEntry(entry: TaskEntry | null | undefined): boolean {
		return entry != null && this.isUnsupportedType(entry.type);
	}

	/** 队列中未登记类型条目的下标（升序；空数组表示没有） */
	get unsupportedIndices(): number[] {
		const indices: number[] = [];
		for (let index = 0; index < this.queue.length; index += 1) {
			if (this.isUnsupportedType(this.queue[index].type)) {
				indices.push(index);
			}
		}
		return indices;
	}

	/** 以服务端上报覆盖未登记类型集合（缺席视为没有） */
	#applyUnknownEntries(entries: UnknownTaskEntry[] | undefined): void {
		const types: string[] = [];
		for (const item of Array.isArray(entries) ? entries : []) {
			if (
				item &&
				typeof item.type === 'string' &&
				item.type.length > 0 &&
				!types.includes(item.type)
			) {
				types.push(item.type);
			}
		}
		this.unsupportedTypes = types;
	}

	/** 条目运行状态；未参与/未开始返回 idle */
	entryStatus(index: number): EntryRunStatus {
		return this.entryStatuses[index] ?? 'idle';
	}

	/** 当前正在执行的链对应的队列条目下标（无运行链返回 null） */
	get currentEntryIndex(): number | null {
		if (!this.running) {
			return null;
		}
		for (let i = this.chains.length - 1; i >= 0; i -= 1) {
			const chain = this.chains[i];
			if (chain.status !== 'running') {
				continue;
			}
			if (chain.task_id > 0) {
				const index = this.#taskIdToIndex.get(chain.task_id);
				if (index !== undefined && index >= 0 && index < this.queue.length) {
					return index;
				}
			}
			if (chain.task_chain) {
				const matched = this.activeTasks.find(
					(task) =>
						task.type === chain.task_chain && task.index >= 0 && task.index < this.queue.length
				);
				if (matched) {
					return matched.index;
				}
			}
		}
		for (const task of this.activeTasks) {
			if (task.status === 'running' && task.index >= 0 && task.index < this.queue.length) {
				return task.index;
			}
		}
		if (this.currentChain) {
			for (const task of this.activeTasks) {
				if (task.type === this.currentChain && task.index >= 0 && task.index < this.queue.length) {
					return task.index;
				}
			}
		}
		return null;
	}

	/** App 启动调用一次：监听 WS 重连并自拉 status + 队列 */
	init(): void {
		if (this.#initialized) {
			return;
		}
		this.#initialized = true;
		this.#wasOnline = ws.connection === 'online';
		$effect.root(() => {
			$effect(() => {
				const online = ws.connection === 'online';
				const entered = online && !this.#wasOnline;
				this.#wasOnline = online;
				if (entered) {
					// 清理/自拉不追踪运行态，否则每次事件都会重跑重拉
					untrack(() => {
						void this.#resyncOnline();
					});
				}
			});
		});
		if (this.#wasOnline) {
			void this.#resyncOnline();
		}
	}

	descriptorFor(type: string): TaskTypeDescriptor | undefined {
		return this.descriptors.find((descriptor) => descriptor.type === type);
	}

	select(index: number): void {
		if (index >= 0 && index < this.queue.length) {
			this.selectedIndex = index;
		}
	}

	/** 添加任务并选中之（运行中结构锁定） */
	addTask(type: string): boolean {
		if (this.running || this.isUnsupportedType(type)) {
			return false;
		}
		if (type === 'StartUp' && this.hasStartUp) {
			return false;
		}
		this.queue.push(
			type === 'Recruit'
				? newRecruit()
				: type === 'Infrast'
					? newInfrast()
					: { type, enabled: true, params: type === 'Fight' ? { series: 0 } : {} }
		);
		if (this.entryStatuses.length > 0) {
			this.entryStatuses.push('idle');
		}
		this.selectedIndex = this.queue.length - 1;
		return true;
	}

	/** 重命名条目：空名删除自定义名回退类型标签（运行中锁定，只改本地 dirty） */
	renameTask(index: number, rawName: string): boolean {
		if (this.running) {
			return false;
		}
		const entry = this.queue[index];
		if (!entry) {
			return false;
		}
		const name = normalizeTaskName(rawName);
		if (name.length === 0) {
			if (!Object.prototype.hasOwnProperty.call(entry, 'name')) {
				return false;
			}
			delete entry.name;
			return true;
		}
		if (entry.name === name) {
			return false;
		}
		entry.name = name;
		return true;
	}

	/** 复制条目：深拷贝参数及界面偏好，插入原条目后并选中；StartUp 与未登记类型不允许复制 */
	copyTask(index: number): boolean {
		if (this.running) {
			return false;
		}
		const source = this.queue[index];
		if (!source || source.type === 'StartUp' || this.isUnsupportedType(source.type)) {
			return false;
		}
		const displayNames = this.queue.map((entry) =>
			taskEntryDisplayName(entry, this.descriptorFor(entry.type))
		);
		const sourceName = taskEntryDisplayName(source, this.descriptorFor(source.type));
		const copy: TaskEntry = {
			...cloneJson(source),
			name: nextCopyName(sourceName, displayNames)
		};
		clearTaskRecords(copy);
		const insertAt = index + 1;
		this.queue.splice(insertAt, 0, copy);
		if (this.entryStatuses.length > index) {
			this.entryStatuses.splice(insertAt, 0, 'idle');
		}
		this.#taskIdToIndex.clear();
		this.selectedIndex = insertAt;
		return true;
	}

	removeTask(index: number): boolean {
		if (this.running || index < 0 || index >= this.queue.length) {
			return false;
		}
		this.stoneOnce.delete(this.queue[index]);
		this.expediteOnce.delete(this.queue[index]);
		this.queue.splice(index, 1);
		if (this.entryStatuses.length > index) {
			this.entryStatuses.splice(index, 1);
		}
		this.#taskIdToIndex.clear();
		const selected = this.selectedIndex;
		if (this.queue.length === 0) {
			this.selectedIndex = null;
		} else if (selected === null) {
			this.selectedIndex = 0;
		} else if (index < selected) {
			this.selectedIndex = selected - 1;
		} else if (index === selected) {
			this.selectedIndex = Math.min(index, this.queue.length - 1);
		}
		return true;
	}

	moveTask(index: number, delta: -1 | 1): boolean {
		return this.reorderTask(index, index + delta);
	}

	/**
	 * 移除全部未登记类型的条目（运行中结构锁定）。
	 * 只改本地草稿，需保存后才会从配置中消失；返回是否有条目被移除。
	 */
	removeUnsupported(): boolean {
		if (this.running) {
			return false;
		}
		const indices = this.unsupportedIndices;
		if (indices.length === 0) {
			return false;
		}
		for (let i = indices.length - 1; i >= 0; i -= 1) {
			const index = indices[i];
			const entry = this.queue[index];
			this.stoneOnce.delete(entry);
			this.expediteOnce.delete(entry);
			this.queue.splice(index, 1);
			if (this.entryStatuses.length > index) {
				this.entryStatuses.splice(index, 1);
			}
		}
		this.#taskIdToIndex.clear();
		this.#normalizeSelection();
		return true;
	}

	/** 拖拽/菜单重排：把 fromIndex 条目移动到 toIndex（运行中锁定） */
	reorderTask(fromIndex: number, toIndex: number): boolean {
		if (this.running) {
			return false;
		}
		const length = this.queue.length;
		if (
			fromIndex < 0 ||
			fromIndex >= length ||
			toIndex < 0 ||
			toIndex >= length ||
			fromIndex === toIndex
		) {
			return false;
		}
		const [entry] = this.queue.splice(fromIndex, 1);
		this.queue.splice(toIndex, 0, entry);
		if (this.entryStatuses.length > fromIndex && this.entryStatuses.length > toIndex) {
			const [status] = this.entryStatuses.splice(fromIndex, 1);
			this.entryStatuses.splice(toIndex, 0, status);
		}
		this.#taskIdToIndex.clear();
		const selected = this.selectedIndex;
		if (selected === fromIndex) {
			this.selectedIndex = toIndex;
		} else if (
			selected !== null &&
			fromIndex < toIndex &&
			selected > fromIndex &&
			selected <= toIndex
		) {
			this.selectedIndex = selected - 1;
		} else if (
			selected !== null &&
			fromIndex > toIndex &&
			selected >= toIndex &&
			selected < fromIndex
		) {
			this.selectedIndex = selected + 1;
		}
		return true;
	}

	setEnabled(index: number, enabled: boolean): boolean {
		if (this.running) {
			return false;
		}
		const entry = this.queue[index];
		if (!entry) {
			return false;
		}
		entry.enabled = enabled;
		if (this.entryStatuses[index] !== undefined) {
			this.entryStatuses[index] = 'idle';
		}
		return true;
	}

	/** 全选：所有条目启用（MaaWeb 不照搬 WPF 跳过 Roguelike/Custom，全部条目统一受 enabled 控制） */
	selectAllEnabled(): boolean {
		if (this.running) {
			return false;
		}
		return this.#applyEnabled(() => true);
	}

	/** 反选：翻转各条目 enabled（仅修改实际变化的条目；运行中锁定） */
	invertEnabled(): boolean {
		if (this.running) {
			return false;
		}
		return this.#applyEnabled((entry) => !entry.enabled);
	}

	#applyEnabled(next: (entry: TaskEntry) => boolean): boolean {
		let changed = false;
		for (let index = 0; index < this.queue.length; index += 1) {
			const entry = this.queue[index];
			const enabled = next(entry);
			if (entry.enabled === enabled) {
				continue;
			}
			entry.enabled = enabled;
			if (this.entryStatuses[index] !== undefined) {
				this.entryStatuses[index] = 'idle';
			}
			changed = true;
		}
		return changed;
	}

	/** 组合控件一次提交参数与停用偏好，不改变队列结构。 */
	setRecruitOptions(index: number, { params, gui }: TaskEntry): void {
		const entry = this.queue[index];
		if (entry?.type !== 'Recruit') return;
		entry.params = params;
		if (gui) entry.gui = gui;
		else delete entry.gui;
	}

	setParams(index: number, params: Record<string, unknown>): boolean {
		const entry = this.queue[index];
		if (!entry) {
			return false;
		}
		if (entry.type === 'Fight') {
			const fight = entry.gui?.fight;
			const stage = params.stage ?? '';
			if (fight?.stage_plan && typeof stage === 'string') {
				fight.stage_plan[0] = stage;
			}
			if (
				params.drops &&
				typeof params.drops === 'object' &&
				Object.keys(params.drops).length &&
				fight
			) {
				delete fight.inventory_target;
				delete fight.disabled_drop;
			}
			if (Number(params.stone) > 0) this.stoneOnce.delete(entry);
			entry.params = params;
		} else if (entry.type === 'Recruit') {
			this.setRecruitOptions(index, reconcileRecruitCache({ ...entry, params }));
		} else if (entry.type === 'Infrast') {
			// 原始 JSON 切换文件时不继承上一份方案的自动选班偏好。
			if (entry.params.filename !== params.filename) updateInfrast(entry, { plan_auto: undefined });
			entry.params = params;
			// 原始 JSON 改了 facility 后重建已存房间表，避免 gui 与参数不一致。
			reconcileInfrastRooms(entry);
			ensureInfrastDefaults(entry);
		} else {
			entry.params = params;
		}
		return true;
	}

	/** 开始唤醒账号切换开关：仅存于条目 gui.startup，不写入发送 core 的 params。 */
	setStartupAccountSwitch(index: number, enabled: boolean): boolean {
		const entry = this.queue[index];
		if (entry?.type !== 'StartUp') {
			return false;
		}
		const current = entry.gui?.startup?.account_switch_enabled;
		if (current === enabled) {
			return false;
		}
		const gui = { ...entry.gui };
		const startup = {
			...(gui.startup && typeof gui.startup === 'object' ? gui.startup : {})
		};
		startup.account_switch_enabled = enabled;
		gui.startup = startup;
		entry.gui = gui;
		return true;
	}

	/** 单字段更新（保留未知 params 键；undefined 删除字段以使用 core 默认值） */
	setParam(index: number, field: string, value: unknown): boolean {
		const entry = this.queue[index];
		if (!entry) {
			return false;
		}
		if (value === undefined) {
			if (!Object.prototype.hasOwnProperty.call(entry.params, field)) {
				return false;
			}
			delete entry.params[field];
			return true;
		}
		if (jsonEqual(entry.params[field], value)) {
			return false;
		}
		entry.params[field] = value;
		return true;
	}

	dismissStructureConflict(): void {
		this.structureConflict = false;
	}

	dismissConnectionRequired(): void {
		this.connectionRequired = false;
	}

	#normalizeSelection(): void {
		if (this.queue.length === 0) {
			this.selectedIndex = null;
			return;
		}
		const selected = this.selectedIndex;
		if (selected === null || selected < 0 || selected >= this.queue.length) {
			this.selectedIndex = 0;
		}
	}

	/** 首次进页面（或初始化）确保描述符与队列各拉一次（在途去重） */
	async ensureLoaded(): Promise<void> {
		await Promise.all([
			this.descriptorsLoaded ? Promise.resolve() : this.loadTypes(),
			this.loaded ? Promise.resolve() : this.loadQueue()
		]);
	}

	/** GET /api/tasks/types：成功缓存，失败下次重试；不打断只读展示 */
	async loadTypes(): Promise<void> {
		if (this.descriptorsLoaded) {
			return;
		}
		if (this.#typesPromise) {
			return this.#typesPromise;
		}
		const task = (async () => {
			try {
				const res = await apiFetch<TaskTypesResponse>('/api/tasks/types');
				if (Array.isArray(res?.types)) {
					this.descriptors = res.types;
					this.descriptorsLoaded = true;
				}
			} catch {
				// 描述符失败不阻断队列展示；下次 ensureLoaded/重连重试
			} finally {
				this.#typesPromise = null;
			}
		})();
		this.#typesPromise = task;
		return task;
	}

	/** GET /api/tasks：以服务端真值覆盖队列并重置 dirty 基线 */
	async loadQueue(): Promise<boolean> {
		if (this.#queuePromise) {
			return this.#queuePromise;
		}
		const task = (async () => {
			try {
				const res = await apiFetch<TasksResponse>('/api/tasks');
				const next = Array.isArray(res?.queue) ? cloneQueue(res.queue) : [];
				for (const entry of next) ensureInfrastDefaults(entry);
				this.#applyUnknownEntries(res?.unknown_entries);
				this.stoneOnce.clear();
				this.expediteOnce.clear();
				this.#setBaseline(next);
				this.loaded = true;
				if (this.running) {
					if (this.entryStatuses.length > next.length) {
						this.entryStatuses = this.entryStatuses.slice(0, next.length);
					}
				} else {
					this.#clearEntryStatuses();
				}
				this.#normalizeSelection();
				return true;
			} catch {
				return false;
			} finally {
				this.#queuePromise = null;
			}
		})();
		this.#queuePromise = task;
		return task;
	}

	#ensureEntryStatuses(): void {
		if (this.entryStatuses.length === this.queue.length) {
			return;
		}
		const next: EntryRunStatus[] = [];
		for (let index = 0; index < this.queue.length; index += 1) {
			const current = this.entryStatuses[index];
			next.push(current ?? (this.queue[index]?.enabled ? 'idle' : 'skipped'));
		}
		this.entryStatuses = next;
	}

	#clearEntryStatuses(): void {
		this.entryStatuses = [];
		this.#taskIdToIndex.clear();
		this.#runIndices = null;
	}

	#resetEntryStatusesForStart(selected: Set<number> | null): void {
		this.entryStatuses = this.queue.map((entry, index) => {
			if (selected !== null) {
				return selected.has(index) ? 'pending' : 'skipped';
			}
			return entry.enabled ? 'pending' : 'skipped';
		});
		this.#taskIdToIndex.clear();
		this.#runIndices = selected;
	}

	#setEntryStatus(index: number, status: EntryRunStatus): void {
		if (index < 0 || index >= this.queue.length) {
			return;
		}
		if (this.entryStatuses.length !== this.queue.length) {
			this.#ensureEntryStatuses();
		}
		const current = this.entryStatuses[index];
		// 终态不回退（防止 3s 轮询/迟到事件把已完成或出错条目降级）
		if (isTerminalEntryStatus(current)) {
			return;
		}
		// stopped 不被迟到的 pending/running 快照复活；completed/error 可覆盖 stopped
		if (current === 'stopped' && (status === 'pending' || status === 'running')) {
			return;
		}
		if (current !== status) {
			this.entryStatuses[index] = status;
		}
	}

	#applyChainsToEntries(): void {
		for (const chain of this.chains) {
			if (chain.task_id <= 0) {
				continue;
			}
			const index = this.#taskIdToIndex.get(chain.task_id);
			if (index !== undefined) {
				this.#setEntryStatus(index, chain.status);
			}
		}
	}

	#applyActiveTasks(tasks: ActiveTaskStatus[]): void {
		for (const task of tasks) {
			if (
				typeof task.task_id === 'number' &&
				typeof task.index === 'number' &&
				Number.isFinite(task.task_id) &&
				Number.isFinite(task.index)
			) {
				this.#taskIdToIndex.set(task.task_id, task.index);
			}
		}
		if (this.queue.length === 0) {
			return;
		}
		this.#ensureEntryStatuses();
		for (const task of tasks) {
			if (task.index < 0 || task.index >= this.queue.length) {
				continue;
			}
			const status = entryStatusFromActive(task.status);
			if (status) {
				this.#setEntryStatus(task.index, status);
			}
		}
		this.#applyChainsToEntries();
	}

	/** 后端按启用顺序追加 core 任务：首个 start 事件尚未拿到 active_tasks 时按顺序兜底 */
	#claimPendingIndexForTask(taskId: number): number | undefined {
		if (taskId <= 0) {
			return undefined;
		}
		this.#ensureEntryStatuses();
		const mappedIndices = new Set(this.#taskIdToIndex.values());
		for (let index = 0; index < this.queue.length; index += 1) {
			const inSelection =
				this.#runIndices !== null
					? this.#runIndices.has(index)
					: Boolean(this.queue[index]?.enabled);
			if (!inSelection || mappedIndices.has(index)) {
				continue;
			}
			const status = this.entryStatuses[index];
			if (status === 'pending' || status === 'idle') {
				this.#taskIdToIndex.set(taskId, index);
				return index;
			}
		}
		return undefined;
	}

	#requestStatusSync(): void {
		if (this.#statusSyncPromise) {
			return;
		}
		this.#statusSyncPromise = this.#syncStatus().finally(() => {
			this.#statusSyncPromise = null;
		});
	}

	/** 保存或启动前检查本地草稿和 descriptor 已知字段，未知 params 键放行。 */
	#preflightError(action: 'save' | 'start'): Message | null {
		const draftError = getParamDraftError();
		if (draftError) {
			return { key: draftError };
		}
		for (let index = 0; index < this.queue.length; index += 1) {
			const entry = this.queue[index];
			const descriptor = this.descriptorFor(entry.type);
			if (!descriptor) {
				continue;
			}
			if (
				entry.type === 'Fight' &&
				Number(entry.params.stone) > 0 &&
				!entry.gui?.fight?.allow_use_stone_save
			) {
				return { key: 'Web.Fight.StoneConfirm' };
			}
			// 保存校验整队。启动时由 daemon 按选区和周排班复核文件，避免旧目录或未选项阻塞启动。
			const issues =
				entry.type === 'Infrast' && action === 'save'
					? validateInfrastEntry(descriptor, entry, infrastPlans.catalog)
					: validateTaskEntry(descriptor, entry.params);
			const issue = issues[0];
			if (!issue) {
				continue;
			}
			const labelKey = fieldLabelKey(entry.type, issue.field);
			return {
				key: 'Web.Error.InvalidTaskEntry',
				params: {
					index,
					field: labelKey ? t(labelKey) : issue.field,
					reason: t(issue.reason)
				}
			};
		}
		return null;
	}

	/** PUT /api/tasks 是队列页唯一保存通道：成功清 dirty；错误 toast + 必要时重拉对齐 */
	async save(): Promise<boolean> {
		if (this.saving) {
			return false;
		}
		const preflight = this.#preflightError('save');
		if (preflight) {
			toast.error(tm(preflight));
			return false;
		}
		this.saving = true;
		try {
			const source_indices = this.#structureEdited
				? this.queue.map((entry) => this.#sourceIndices.get(entry) ?? null)
				: undefined;
			const res = await apiFetch<PutTasksResponse>('/api/tasks', {
				method: 'PUT',
				headers: { 'Content-Type': 'application/json' },
				body: JSON.stringify({ queue: this.queue, source_indices })
			});
			const next = Array.isArray(res?.queue) ? cloneQueue(res.queue) : cloneQueue(this.queue);
			const previous = this.queue;
			const sameStructure =
				next.length === previous.length &&
				next.every(
					(entry, index) =>
						entry.type === previous[index]?.type && entry.enabled === previous[index]?.enabled
				);
			const once = previous.map((entry) => this.stoneOnce.has(entry));
			const expedite = previous.map((entry) => this.expediteOnce.has(entry));
			this.stoneOnce.clear();
			this.expediteOnce.clear();
			this.#setBaseline(next);
			this.#applyUnknownEntries(res?.unknown_entries);
			if (sameStructure)
				this.queue.forEach((entry, i) => {
					if (once[i]) this.stoneOnce.add(entry);
					if (expedite[i]) this.expediteOnce.add(entry);
				});
			if (!this.running) {
				if (!sameStructure) {
					this.#clearEntryStatuses();
				} else if (this.entryStatuses.length !== next.length) {
					this.entryStatuses = this.entryStatuses.slice(0, next.length);
				}
			} else if (this.entryStatuses.length !== next.length) {
				this.entryStatuses = this.entryStatuses.slice(0, next.length);
			}
			this.structureConflict = false;
			this.#normalizeSelection();
			const liveCount = Array.isArray(res?.live_indices) ? res.live_indices.length : 0;
			if (liveCount > 0) {
				const message: Message = {
					key: 'Web.Tasks.Toast.LiveUpdated',
					params: { count: liveCount }
				};
				toast.success(tm(message));
			}
			return true;
		} catch (error) {
			this.#toastError(error);
			if (error instanceof ApiError && error.code === 'task_structure_locked') {
				// 他端并发修改结构：Alert 提示并强制重拉服务端真值
				this.structureConflict = true;
				await this.loadQueue();
			} else if (error instanceof ApiError && error.code === 'invalid_task_entry') {
				// 400 服务端兜底校验失败：重拉服务端真值对齐
				await this.loadQueue();
			}
			// 409 task_params_rejected 不落盘：保持 dirty（本地值即重试值）
			return false;
		} finally {
			this.saving = false;
		}
	}

	/** dirty 先 save（失败中止）；POST /api/start 202 即受理并进入轮询 */
	async start(): Promise<boolean> {
		return this.#startWith('all');
	}

	/** 单次运行指定条目（即使 enabled=false；不修改持久 enabled，对齐 WPF RunOnce） */
	async runOnce(index: number): Promise<boolean> {
		if (this.running || this.linking || index < 0 || index >= this.queue.length) {
			return false;
		}
		return this.#startWith('once', index);
	}

	/** 从指定条目起运行后续启用条目（跳过前置与禁用项，对齐 WPF RunTasksFromHere） */
	async runFromHere(index: number): Promise<boolean> {
		if (this.running || this.linking || index < 0 || index >= this.queue.length) {
			return false;
		}
		return this.#startWith('from_here', index);
	}

	#selectionFor(mode: 'all' | 'once' | 'from_here', index?: number): Set<number> | null {
		if (mode === 'all') {
			return null;
		}
		if (mode === 'once') {
			return new SvelteSet(index === undefined ? [] : [index]);
		}
		const selected = new SvelteSet<number>();
		for (let i = index ?? 0; i < this.queue.length; i += 1) {
			if (this.queue[i]?.enabled) {
				selected.add(i);
			}
		}
		return selected;
	}

	/**
	 * 本轮选区内第一个未登记类型的下标（无则 null）。
	 * daemon 同样拒绝（409 unknown_task_type）；此处先拦下以免白跑一次保存/连接。
	 */
	#blockedUnsupportedIndex(mode: 'all' | 'once' | 'from_here', index?: number): number | null {
		const selected = this.#selectionFor(mode, index);
		const indices = selected
			? [...selected]
			: this.queue.flatMap((entry, i) => (entry.enabled ? [i] : []));
		for (const i of indices) {
			if (this.isUnsupportedType(this.queue[i]?.type ?? '')) {
				return i;
			}
		}
		return null;
	}

	async #startWith(mode: 'all' | 'once' | 'from_here', index?: number): Promise<boolean> {
		if (this.starting || this.stopping || this.linking) {
			return false;
		}
		const blocked = this.#blockedUnsupportedIndex(mode, index);
		if (blocked !== null) {
			toast.error(
				t('Web.Tasks.UnsupportedRunBlocked', {
					index: blocked,
					type: this.queue[blocked]?.type ?? ''
				})
			);
			return false;
		}
		this.starting = true;
		this.#startFailedBeforeAccepted = false;
		try {
			if (!this.dirty) {
				const error = this.#preflightError('start');
				if (error) {
					toast.error(tm(error));
					return false;
				}
			}
			if (this.dirty) {
				const saved = await this.save();
				if (!saved) {
					return false;
				}
			}
			const selected =
				this.#selectionFor(mode, index) ??
				new SvelteSet(this.queue.flatMap((entry, i) => (entry.enabled ? [i] : [])));
			const fight_stone_once = [...selected].flatMap((i) => {
				const entry = this.queue[i];
				return this.stoneOnce.has(entry)
					? [{ index: i, count: entry.gui?.fight?.disabled_stone ?? 1, entry }]
					: [];
			});
			const recruit_expedite_once = [...selected].flatMap((i) => {
				const entry = this.queue[i];
				return entry?.type === 'Recruit' && this.expediteOnce.has(entry)
					? [{ index: i, entry }]
					: [];
			});
			const init: RequestInit = { method: 'POST' };
			if (mode !== 'all' || fight_stone_once.length || recruit_expedite_once.length) {
				init.headers = { 'Content-Type': 'application/json' };
				init.body = JSON.stringify({ mode, index, fight_stone_once, recruit_expedite_once });
			}
			const accepted = await apiFetch<StartAccepted>('/api/start', init);
			// 一次性开关在受理后即消耗：本轮未选中的条目也不保留到下一轮，
			// 自动连接失败也不会带回，需重新勾选。
			for (const item of fight_stone_once) this.stoneOnce.delete(item.entry);
			this.expediteOnce.clear();
			for (const skipped of accepted.skipped_indices ?? []) selected.delete(skipped);
			if (!this.#runLive) {
				this.chains = [];
				this.summary = null;
			}
			const failedEarly = this.#startFailedBeforeAccepted;
			this.#startFailedBeforeAccepted = false;
			this.activeTasks = [];
			this.stopping = false;
			this.connectionRequired = false;
			if (accepted.connecting) {
				if (failedEarly) {
					// start_failed 已先于 202 响应处理（toast/清状态均已做过）
					this.running = false;
					this.linking = false;
					this.#clearEntryStatuses();
					void this.#syncStatus();
					return true;
				}
				this.#resetEntryStatusesForStart(selected);
				// 自动连接阶段：状态以 status.starting / task_chain / start_failed 收敛
				this.running = false;
				this.linking = true;
				this.#startPolling();
				void this.#requestStatusSync();
				return true;
			}
			this.#resetEntryStatusesForStart(selected);
			this.running = true;
			this.#startPolling();
			void this.#requestStatusSync();
			return true;
		} catch (error) {
			this.#toastError(error);
			if (error instanceof ApiError && error.code === 'task_running') {
				// 本地状态滞后（如漏帧/他端已启动）：拉快照对齐
				await this.#syncStatus();
			} else if (
				error instanceof ApiError &&
				(error.code === 'not_connected' || error.code === 'connection_not_configured')
			) {
				this.connectionRequired = true;
				await this.#syncStatus();
			}
			return false;
		} finally {
			this.starting = false;
		}
	}

	/** 工具不保存队列草稿，不触碰队列进度；202 后以快照收敛自动连接与极快完成。 */
	async startRecognition(type: RecognitionType): Promise<void> {
		try {
			await this.#startTool(type);
		} catch (error) {
			this.#toastError(error);
		}
	}

	startCopilot(request: CopilotStartRequest): Promise<void> {
		return this.#startTool(request.task_type ?? 'Copilot', request);
	}

	async #startTool(
		type: RecognitionType | CopilotTaskType,
		copilot?: CopilotStartRequest
	): Promise<void> {
		if (this.running || this.linking || this.starting || this.stopping || this.disconnecting) {
			throw new ApiError(409, 'task_running');
		}
		this.starting = true;
		this.connectionRequired = false;
		if (copilot) this.copilotRun = { status: 'pending' };
		try {
			const accepted = await apiFetch<StartAccepted>(
				copilot ? '/api/copilot' : `/api/tools/${type.toLowerCase()}/start`,
				{
					method: 'POST',
					...(copilot && {
						headers: { 'Content-Type': 'application/json' },
						body: JSON.stringify(copilot)
					})
				}
			);
			// 只在尚未收到链事件时使用 202，避免把极快完成/失败的作业复活。
			if (copilot && this.copilotRun?.status === 'pending') {
				this.toolRun = true;
				this.toolType = type;
				this.linking = !!accepted.connecting;
				this.running = accepted.started;
				this.#startPolling();
			}
		} catch (error) {
			this.connectionRequired =
				error instanceof ApiError &&
				(error.code === 'connection_not_configured' || error.code === 'not_connected');
			if (copilot && this.copilotRun?.status === 'pending') {
				this.copilotRun = {
					status: 'error',
					error: apiErrorToMessage(error),
					errorCode: error instanceof ApiError ? error.code : undefined
				};
			}
			throw error;
		} finally {
			await this.#syncStatus();
			this.starting = false;
		}
	}

	/** POST /api/stop 202 即受理不本地等待；409 not_running 按竞态收敛 */
	async stop(): Promise<boolean> {
		const wasLinking = this.linking && !this.running;
		const wasCopilot = this.copilotActive;
		if ((!this.running && !this.linking) || this.stopping) {
			return false;
		}
		this.stopping = true;
		if (wasLinking) {
			this.linking = false;
		}
		try {
			const accepted = await apiFetch<StopAccepted>('/api/stop', { method: 'POST' });
			if (wasLinking && accepted.cancelled) {
				if (wasCopilot) this.copilotRun = { status: 'stopped' };
				this.stopping = false;
				this.#stopPolling();
				if (!this.toolRun) this.#clearEntryStatuses();
				void this.#syncStatus();
				return true;
			}
			if (wasLinking) {
				// 连接完成与停止竞态：任务已在后台启动，交由 task_chain/status 收敛
				this.running = true;
				this.#startPolling();
				void this.#syncStatus();
			}
			return true;
		} catch (error) {
			if (error instanceof ApiError && error.code === 'not_running') {
				if (wasLinking) {
					this.linking = false;
				}
				if (!this.toolRun) this.#convergeStopped();
				else this.stopping = false;
				void this.#syncStatus();
				return true;
			}
			if (wasLinking) {
				this.linking = true;
			}
			this.stopping = false;
			this.#toastError(error);
			return false;
		}
	}

	/** 空闲态断开当前设备连接；下次 Start 会按保存配置自动重连 */
	async disconnect(): Promise<boolean> {
		if (this.running || this.linking || this.disconnecting) {
			return false;
		}
		this.disconnecting = true;
		try {
			await apiFetch('/api/disconnect', { method: 'POST' });
			this.connectionRequired = false;
			await this.#syncStatus();
			return true;
		} catch (error) {
			this.#toastError(error);
			if (
				error instanceof ApiError &&
				(error.code === 'not_connected' || error.code === 'task_running')
			) {
				await this.#syncStatus();
			}
			return false;
		} finally {
			this.disconnecting = false;
		}
	}

	/** 统一错误反馈：Message → tm 渲染（不存已渲染字符串） */
	#toastError(error: unknown): void {
		const message = apiErrorToMessage(error);
		toast.error(tm(message));
	}

	/** WS 回 online：服务端不推初始帧/无重放，自拉 status 快照 + 重拉队列 */
	async #resyncOnline(): Promise<void> {
		const wasTool = this.toolRun;
		await this.#syncStatus();
		// 识别期间重连不能用磁盘队列覆盖仍在编辑的草稿。
		if ((wasTool || this.toolRun) && this.dirty) return;
		// 强制重拉队列（ensureLoaded 会因 loaded 跳过；多客户端下队列可能已被他端改写）
		await Promise.all([this.loadTypes(), this.loadQueue()]);
		if (this.toolRun) return;
		if (this.running) {
			// 首拉时队列可能晚于 status 就绪：队列到位后按快照重建条目状态
			this.#applyActiveTasks(this.activeTasks);
		} else {
			this.#clearEntryStatuses();
		}
	}

	async #syncStatus(): Promise<void> {
		// 请求在途时 WS 可能已经开链、停止或完成。过期快照不能覆盖新一轮或终态。
		const revision = ++this.#runRevision;
		const run = this.copilotRun;
		const snapshot = await refreshStatus();
		if (!snapshot || revision !== this.#runRevision || run !== this.copilotRun) {
			return;
		}
		this.#applySnapshot(snapshot);
	}

	#applySnapshot(snapshot: StatusSnapshot): void {
		if (snapshot.connected) {
			this.connectionRequired = false;
		}
		this.activeTasks = Array.isArray(snapshot.active_tasks) ? snapshot.active_tasks : [];
		this.currentChain = snapshot.running ? snapshot.current_chain : null;
		const wasTool = this.toolRun;
		this.toolRun = snapshot.run_source === 'tool';
		this.toolType = this.toolRun ? (snapshot.tool_type ?? this.currentChain) : null;
		const copilotStatus = this.copilotRun?.status;
		if (this.toolRun && isCopilotChain(this.currentChain)) {
			if (copilotStatus !== 'running') this.copilotRun = { status: 'running' };
		} else if (
			copilotStatus === 'running' ||
			(copilotStatus === 'pending' && !this.copilotActive)
		) {
			// 重连或漏帧时只知道该轮已结束，不能推断成功。
			this.copilotRun = { status: 'unknown' };
		}
		if (this.toolRun) {
			this.running = snapshot.running;
			this.linking = !!snapshot.starting && !this.stopping;
			this.#startPolling();
			return;
		}
		if (wasTool) this.linking = false;
		if (snapshot.running) {
			this.running = true;
			this.linking = false;
			this.#applyActiveTasks(this.activeTasks);
			this.#startPolling();
			return;
		}
		this.running = false;
		if (snapshot.starting === true) {
			// 自动连接→启动窗口：保持轮询，不把条目收敛为已停止；
			// 取消请求在途时不让过期快照复活 connecting 状态
			if (!this.stopping) {
				this.linking = true;
			}
			this.#startPolling();
			return;
		}
		this.stopping = false;
		if (this.linking) {
			// 自动连接失败/已取消（失败原因另由 start_failed 提示）：清空条目状态
			this.linking = false;
			this.#runLive = false;
			this.#runIndices = null;
			this.#stopPolling();
			this.#clearEntryStatuses();
			return;
		}
		this.#runLive = false;
		this.#runIndices = null;
		this.#stopPolling();
		// 快照显示已停但事件可能尚未到达：收敛未完成条目为 stopped，不伪造 completed
		this.#convergeUnfinishedEntries();
	}

	#onStartFailed(data: unknown): void {
		if (!data || typeof data !== 'object') {
			return;
		}
		if (this.starting && !this.running && !this.linking) {
			this.#startFailedBeforeAccepted = true;
		}
		const payload = data as Partial<StartFailedPayload>;
		const phase = payload.phase;
		const code = typeof payload.code === 'string' ? payload.code : '';
		const why = typeof payload.why === 'string' ? payload.why : '';
		const message: Message =
			phase === 'connect' || code === 'connect_failed'
				? why
					? { key: 'Web.Tasks.AutoConnectFailedWithReason', params: { why } }
					: { key: 'Web.Tasks.AutoConnectFailed' }
				: apiCodeToMessage(code, payload.params);
		if (isCopilotChain(payload.tool_type) && this.copilotRun?.status === 'pending') {
			this.copilotRun = { status: 'error', error: message, errorCode: code };
		}
		if (!this.running) {
			this.linking = false;
			this.stopping = false;
			this.#stopPolling();
			if (payload.run_source !== 'tool') this.#clearEntryStatuses();
		}
		toast.error(tm(message));
		if (!this.running) {
			void this.#syncStatus();
		}
	}

	#startPolling(): void {
		if (this.#pollTimer !== null) {
			return;
		}
		this.#pollTimer = setInterval(() => {
			void this.#pollOnce();
		}, STATUS_POLL_MS);
	}

	#stopPolling(): void {
		if (this.#pollTimer !== null) {
			clearInterval(this.#pollTimer);
			this.#pollTimer = null;
		}
	}

	async #pollOnce(): Promise<void> {
		if (this.#pollInFlight) {
			return;
		}
		this.#pollInFlight = true;
		try {
			await this.#syncStatus();
		} finally {
			this.#pollInFlight = false;
		}
	}

	#onTaskChain(data: unknown): void {
		if (!data || typeof data !== 'object') {
			return;
		}
		const payload = data as Partial<TaskChainPayload>;
		const action = payload.action;
		if (payload.run_source === 'tool') {
			if (
				isCopilotChain(payload.task_chain) &&
				(action === 'start' || action === 'stopped' || action === 'error' || action === 'completed')
			) {
				this.copilotRun = {
					status: action === 'start' ? 'running' : action,
					taskId: payload.task_id,
					duration: payload.duration_ms
				};
			}
			if (action === 'start') {
				this.#runRevision++;
				this.toolRun = true;
				this.toolType = payload.task_chain ?? null;
				this.running = true;
				this.linking = false;
				this.currentChain = payload.task_chain ?? null;
				this.#startPolling();
			} else if (action === 'stopped') {
				void this.#syncStatus();
			}
			return;
		}
		if (
			action !== 'start' &&
			action !== 'completed' &&
			action !== 'error' &&
			action !== 'stopped' &&
			action !== 'extra'
		) {
			return;
		}
		if (action === 'extra') {
			// extra 仅透传信息（由日志流消费），不改变运行态/链状态
			return;
		}
		const taskId = typeof payload.task_id === 'number' ? payload.task_id : 0;
		const namedChain = typeof payload.task_chain === 'string' ? payload.task_chain : '';

		if (action === 'start') {
			this.#runRevision++;
			this.toolRun = false;
			this.toolType = null;
			if (!this.#runLive) {
				this.chains = [];
				this.summary = null;
				this.#runLive = true;
				// 自动连接期间的快照没有活动任务。首条链开始后立即同步本轮覆盖和选区。
				if (!this.activeTasks.length) this.#requestStatusSync();
			}
			this.running = true;
			this.linking = false;
			this.stopping = false;
			if (namedChain) {
				this.currentChain = namedChain;
			}
			this.#upsertChain(taskId, namedChain, 'start');
			if (typeof payload.index === 'number' && taskId > 0)
				this.#taskIdToIndex.set(taskId, payload.index);
			let entryIndex = taskId > 0 ? this.#taskIdToIndex.get(taskId) : undefined;
			if (entryIndex === undefined && taskId > 0) {
				entryIndex = this.#claimPendingIndexForTask(taskId);
				this.#requestStatusSync();
			}
			if (entryIndex !== undefined) {
				this.#setEntryStatus(entryIndex, 'running');
			}
			this.#startPolling();
			return;
		}

		const durationMs = typeof payload.duration_ms === 'number' ? payload.duration_ms : undefined;
		const errorKind = typeof payload.error_kind === 'string' ? payload.error_kind : undefined;
		const index = this.#findChain(taskId, namedChain);
		if (index >= 0) {
			const chain = this.chains[index];
			if (namedChain) {
				chain.task_chain = namedChain;
			}
			// 对齐 TaskRunTracker：链间等待的 stopped 不覆盖已完成的链
			if (!(action === 'stopped' && chain.status === 'completed')) {
				chain.status = chainStatus(action);
			}
			if (durationMs !== undefined) {
				chain.duration_ms = durationMs;
			}
			if (errorKind !== undefined) {
				chain.error_kind = errorKind;
			}
		} else if (namedChain) {
			this.chains.push({
				task_id: taskId,
				task_chain: namedChain,
				status: chainStatus(action),
				...(durationMs !== undefined ? { duration_ms: durationMs } : {}),
				...(errorKind !== undefined ? { error_kind: errorKind } : {})
			});
		} else if (action === 'stopped') {
			// 空 payload 的 TaskChainStopped 兜底：把最后一条运行中链标停
			const last = this.#findLastChain();
			if (last >= 0) {
				this.chains[last].status = 'stopped';
			}
		}

		const resolvedTaskId =
			taskId > 0 ? taskId : index >= 0 ? (this.chains[index]?.task_id ?? 0) : 0;
		const entryIndex = resolvedTaskId > 0 ? this.#taskIdToIndex.get(resolvedTaskId) : undefined;
		if (entryIndex !== undefined) {
			this.#setEntryStatus(entryIndex, chainStatus(action));
		} else if (resolvedTaskId > 0) {
			// 事件早于首次 active_tasks 快照：立即补拉映射，映射到位后由 chains 回填
			this.#requestStatusSync();
		}

		if (action === 'stopped') {
			this.#markRunEnded();
		} else if (action === 'completed' || action === 'error') {
			if (this.currentChain === null || namedChain === '' || this.currentChain === namedChain) {
				this.currentChain = null;
			}
		}
	}

	#onCompleted(data: unknown): void {
		if (!data || typeof data !== 'object') {
			return;
		}
		const payload = data as Partial<CompletedPayload>;
		if (payload.run_source === 'tool') {
			const chain = Array.isArray(payload.chains)
				? payload.chains.find((item) => isCopilotChain(item?.task_chain))
				: undefined;
			if (chain) {
				this.copilotRun = {
					status:
						chain.status === 'completed' || chain.status === 'error' || chain.status === 'stopped'
							? chain.status
							: 'unknown',
					taskId: chain.task_id,
					duration: payload.duration_ms
				};
			}
			void this.#syncStatus();
			return;
		}
		const chains: CompletedChainSummary[] = Array.isArray(payload.chains)
			? payload.chains.map((item) => ({
					task_id: typeof item?.task_id === 'number' ? item.task_id : 0,
					task_chain: typeof item?.task_chain === 'string' ? item.task_chain : '',
					status: typeof item?.status === 'string' ? item.status : 'completed',
					duration_ms: typeof item?.duration_ms === 'number' ? item.duration_ms : 0,
					error_kind: typeof item?.error_kind === 'string' ? item.error_kind : null
				}))
			: [];
		this.summary = {
			ts: typeof payload.ts === 'number' ? payload.ts : 0,
			task_chain: typeof payload.task_chain === 'string' ? payload.task_chain : '',
			task_id: typeof payload.task_id === 'number' ? payload.task_id : 0,
			finished_tasks: Array.isArray(payload.finished_tasks)
				? payload.finished_tasks.filter((value): value is number => typeof value === 'number')
				: [],
			duration_ms: typeof payload.duration_ms === 'number' ? payload.duration_ms : 0,
			chains
		};
		this.chains = chains.map((item) => ({
			task_id: item.task_id,
			task_chain: item.task_chain,
			status: chainStatus(item.status),
			duration_ms: item.duration_ms,
			...(item.error_kind !== null ? { error_kind: item.error_kind } : {})
		}));
		this.#applyChainsToEntries();
		for (const taskId of this.summary.finished_tasks) {
			const index = this.#taskIdToIndex.get(taskId);
			if (index !== undefined) {
				this.#setEntryStatus(index, 'completed');
			}
		}
		this.#markRunEnded();
	}

	#convergeUnfinishedEntries(): void {
		for (let index = 0; index < this.entryStatuses.length; index += 1) {
			const status = this.entryStatuses[index];
			if (status === 'pending' || status === 'running') {
				this.entryStatuses[index] = 'stopped';
			}
		}
	}

	#markRunEnded(): void {
		this.#convergeUnfinishedEntries();
		this.running = false;
		this.stopping = false;
		this.currentChain = null;
		this.activeTasks = [];
		this.#runLive = false;
		this.#runIndices = null;
		this.#stopPolling();
	}

	#convergeStopped(): void {
		for (const chain of this.chains) {
			if (chain.status === 'running') {
				chain.status = 'stopped';
			}
		}
		this.#markRunEnded();
	}

	#findChain(taskId: number, namedChain: string): number {
		if (taskId > 0) {
			for (let i = this.chains.length - 1; i >= 0; i -= 1) {
				if (this.chains[i].task_id === taskId) {
					return i;
				}
			}
			return -1;
		}
		if (namedChain) {
			for (let i = this.chains.length - 1; i >= 0; i -= 1) {
				if (this.chains[i].task_chain === namedChain) {
					return i;
				}
			}
		}
		return -1;
	}

	#findLastChain(): number {
		return this.chains.length - 1;
	}

	#upsertChain(taskId: number, namedChain: string, action: 'start'): void {
		const index = this.#findChain(taskId, namedChain);
		if (index >= 0) {
			const chain = this.chains[index];
			chain.task_id = taskId || chain.task_id;
			if (namedChain) {
				chain.task_chain = namedChain;
			}
			chain.status = chainStatus(action);
			chain.duration_ms = undefined;
			chain.error_kind = undefined;
			return;
		}
		this.chains.push({
			task_id: taskId,
			task_chain: namedChain,
			status: 'running'
		});
	}
}

export const tasksSession = new TasksSession();
