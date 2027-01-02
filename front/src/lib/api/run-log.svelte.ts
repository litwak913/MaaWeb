import { untrack } from 'svelte';
import { ws } from './ws.svelte.js';
import { isCopilotChain, tasksSession } from './tasks.svelte.js';
import type { Message, MessageKey } from '$lib/i18n/index.svelte.js';
import type {
	CompletedChainSummary,
	CompletedPayload,
	SubtaskPayload,
	TaskChainAction,
	TaskChainPayload
} from './types.js';

/** 环形缓冲上限：Stub 六链/长跑下受控，虚拟列表只渲染视口附近条目 */
const BUFFER_LIMIT = 1000;

export type LogLevel = 'info' | 'success' | 'warning' | 'error';

/** 后端 EventNormalizer 精选的 subtask kind → 文案键。 */
export const SUBTASK_KIND_KEYS = {
	enter_facility: 'Web.Log.Kind.enter_facility',
	product_incorrect: 'Asst.Infrast.ProductIncorrect',
	product_unknown: 'Asst.Infrast.ProductUnknown',
	product_changed: 'Asst.Infrast.ProductChanged',
	product_change_fail: 'Asst.Infrast.ProductChangeFail',
	infrast_recycle_product: 'Asst.Infrast.RecycleProduct',
	infrast_confirm_button: 'Web.Log.Kind.infrast_confirm_button',
	infrast_training_idle: 'Asst.Infrast.TrainingIdle',
	infrast_training_completed: 'Asst.Infrast.TrainingCompleted',
	infrast_training_time_left: 'Web.Log.Kind.infrast_training_time_left',
	infrast_rooms_not_configured: 'Web.Log.Kind.infrast_rooms_not_configured',
	infrast_skipped_weekly_schedule: 'Infrast.SkippedWeeklySchedule',
	infrast_plan_fallback: 'Web.Infrast.PlanFallback',
	credit_full_only_buy_discount: 'Web.Log.Kind.credit_full_only_buy_discount',
	unknown_task: 'Web.Log.Kind.unknown_task',
	dorm_double_confirmed: 'Asst.Infrast.DormDoubleConfirmed',
	credit_fight_completed: 'Web.Log.Kind.credit_fight_completed',
	visit_completed: 'Web.Log.Kind.visit_completed',
	award_monthly_green_completed: 'TaskQueue.Award.MonthlyExchange.Completed',
	award_monthly_yellow_completed: 'TaskQueue.Award.MonthlyExchange.Completed',
	award_monthly_red_completed: 'TaskQueue.Award.MonthlyExchange.Completed',
	award_monthly_green_underfunded: 'TaskQueue.Award.MonthlyExchange.Underfunded',
	award_monthly_yellow_underfunded: 'TaskQueue.Award.MonthlyExchange.Underfunded',
	award_monthly_red_underfunded: 'TaskQueue.Award.MonthlyExchange.Underfunded',
	award_monthly_yellow_balance_unrecognized: 'TaskQueue.Award.MonthlyExchange.BalanceUnrecognized',
	clue_exchange_unlocked: 'Asst.Infrast.ClueExchangeUnlocked',
	copilot_action: 'Asst.Copilot.CurrentSteps',
	copilot_file_read_error: 'Copilot.FileReadError',
	copilot_stage_not_supported: 'Asst.Copilot.UnsupportedStages',
	subtask_error: 'Web.Log.Kind.subtask_error',
	recruit_tags_detected: 'Web.Log.Kind.recruit_tags_detected',
	recruit_special_tag: 'Web.Log.Kind.recruit_special_tag',
	recruit_preserved_tag: 'Web.Log.Kind.recruit_preserved_tag',
	recruit_robot_tag: 'Web.Log.Kind.recruit_robot_tag',
	recruit_result: 'Web.Log.Kind.recruit_result',
	recruit_support_operator: 'Web.Log.Kind.recruit_support_operator',
	recruit_tags_selected: 'Web.Log.Kind.recruit_tags_selected',
	recruit_tags_refreshed: 'Asst.Recruit.LabelsRefreshed',
	recruit_no_permit: 'Web.Log.Kind.recruit_no_permit',
	recruit_permit_reserved: 'Web.Log.Kind.recruit_permit_reserved',
	recruit_permit_count_failed: 'Asst.Recruit.PermitCountRecognitionFailed',
	recruit_error: 'Web.Log.Kind.recruit_error',
	recruit_refresh_confirmed: 'Web.Log.Kind.recruit_refresh_confirmed',
	recruit_confirmed: 'Web.Log.Kind.recruit_confirmed',
	not_enough_staff: 'Asst.Recruit.NotEnoughStaff',
	stage_drops: 'Web.Log.Kind.stage_drops',
	sanity_before_stage: 'Web.Log.Kind.sanity_before_stage',
	fight_times: 'Web.Log.Kind.fight_times',
	stage_queue_mission_completed: 'Web.Log.Kind.stage_queue_mission_completed',
	annihilation_entry_not_found: 'Asst.Fight.AnnihilationEntryNotFound',
	stage_queue_unable_to_agent: 'Web.Log.Kind.stage_queue_unable_to_agent',
	start_game_failed: 'Asst.TaskQueue.FailedToOpenClient',
	stop_game_failed: 'TaskQueue.PostAction.CloseArknightsFailed',
	drops_recognition_error: 'Asst.Drop.RecognitionError',
	check_stage_invalid: 'Web.Log.Kind.check_stage_invalid',
	penguin_upload_skipped: 'Web.Log.Kind.penguin_upload_skipped',
	switch_theme_succeeded: 'TaskQueue.SwitchTheme.Succeeded',
	switch_theme_already_set: 'TaskQueue.SwitchTheme.AlreadySet',
	switch_theme_locked: 'TaskQueue.SwitchTheme.Locked',
	switch_theme_skipped: 'TaskQueue.SwitchTheme.Skipped',
	fight_skipped_weekly_schedule: 'TaskQueue.Fight.SkippedWeeklySchedule',
	fight_skipped_no_open_stage: 'TaskQueue.Fight.SkippedNoOpenStage',
	fight_inventory_unavailable: 'TaskQueue.Fight.SpecifiedDropsInventoryUnavailable',
	fight_inventory_enough: 'TaskQueue.Fight.SpecifiedDropsInventoryEnough',
	switch_theme_not_found: 'TaskQueue.SwitchTheme.NotFound',
	mall_visit_ignored: 'Web.Log.Kind.mall_visit_ignored',
	game_drop: 'Asst.TaskQueue.GameDrop',
	mission_started: 'Asst.Fight.MissionStart',
	stone_used: 'Asst.Fight.StoneUsed',
	acting_command_error: 'Asst.Fight.ActingCommandError',
	mission_failed_stop: 'Asst.Fight.MissionFailedAndStop',
	battle_started: 'Web.Log.Kind.battle_started'
} as const satisfies Record<string, MessageKey>;

const SUBTASK_KIND_KEY_MAP: Record<string, MessageKey> = SUBTASK_KIND_KEYS;

/** 未知 kind 返回 null，由渲染层走 what/why 原文兜底 */
export function subtaskKindKey(kind: string): MessageKey | null {
	return Object.hasOwn(SUBTASK_KIND_KEY_MAP, kind) ? SUBTASK_KIND_KEY_MAP[kind] : null;
}

const CHAIN_ACTION_KEYS: Record<TaskChainAction, MessageKey> = {
	start: 'Web.Log.Kind.task_chain_start',
	completed: 'Web.Log.Kind.task_chain_completed',
	error: 'Web.Log.Kind.task_chain_error',
	stopped: 'Web.Log.Kind.task_chain_stopped',
	extra: 'Web.Log.Kind.task_chain_extra'
};

const CHAIN_ACTION_LEVELS: Record<TaskChainAction, LogLevel> = {
	start: 'info',
	completed: 'success',
	error: 'error',
	stopped: 'warning',
	extra: 'info'
};

/** 日志渲染条目（Message 存待翻译消息，运行时切语言随动） */
export interface LogEntry {
	id: number;
	at: Date;
	level: LogLevel;
	kind: string;
	message: Message;
	params: Record<string, unknown>;
	details?: Record<string, unknown>;
	task_chain?: string;
	task_id?: number;
	action?: TaskChainAction;
	duration_ms?: number;
	error_kind?: string;
	what?: string;
	why?: string;
	finished_tasks?: number[];
	chains?: CompletedChainSummary[];
	run_source?: 'tool';
}

function isRecord(value: unknown): value is Record<string, unknown> {
	return typeof value === 'object' && value !== null && !Array.isArray(value);
}

function asString(value: unknown): string {
	return typeof value === 'string' ? value : '';
}

function asNumber(value: unknown): number | undefined {
	return typeof value === 'number' && Number.isFinite(value) ? value : undefined;
}

function asLevel(value: unknown): LogLevel {
	return value === 'success' || value === 'warning' || value === 'error' ? value : 'info';
}

function toDate(ts: number | undefined): Date {
	return ts !== undefined && ts > 0 ? new Date(ts) : new Date();
}

function sanitizeChains(value: unknown): CompletedChainSummary[] {
	if (!Array.isArray(value)) {
		return [];
	}
	return value.map((item) => {
		const record = isRecord(item) ? item : {};
		const errorKind = asString(record.error_kind);
		return {
			task_id: asNumber(record.task_id) ?? 0,
			task_chain: asString(record.task_chain),
			status: asString(record.status) || 'completed',
			duration_ms: asNumber(record.duration_ms) ?? 0,
			error_kind: errorKind || null
		};
	});
}

/**
 * 运行日志 store：App 启动即收集，页面切换不丢历史。
 * 订阅 subtask / task_chain / completed；WS 真正从非 online 进入 online（重连）
 * 时清空重记——重连无快照重放，subtask 可丢，缺口属预期不试图补齐。
 */
class RunLogStore {
	entries = $state<LogEntry[]>([]);

	#nextId = 0;
	#started = false;
	#wasOnline = ws.connection === 'online';

	start(): void {
		if (this.#started) {
			return;
		}
		this.#started = true;
		ws.on('subtask', (data) => this.#onSubtask(data));
		ws.on('task_chain', (data) => this.#onTaskChain(data));
		ws.on('completed', (data) => this.#onCompleted(data));

		$effect.root(() => {
			$effect(() => {
				const online = ws.connection === 'online';
				const entered = online && !this.#wasOnline;
				this.#wasOnline = online;
				if (entered) {
					// 清理不能追踪 entries，否则每来一条日志都会重跑并清空
					untrack(() => this.#reset());
				}
			});
		});
	}

	clear(): void {
		this.entries.splice(0, this.entries.length);
	}

	#push(entry: Omit<LogEntry, 'id'>): void {
		this.entries.push({ id: this.#nextId++, ...entry });
		const overflow = this.entries.length - BUFFER_LIMIT;
		if (overflow > 0) {
			this.entries.splice(0, overflow);
		}
	}

	#onSubtask(data: unknown): void {
		if (!isRecord(data)) {
			return;
		}
		const payload = data as Partial<SubtaskPayload>;
		const kind = asString(payload.kind) || 'core_event';
		const params = isRecord(payload.params) ? payload.params : {};
		const details = isRecord(payload.details) ? payload.details : undefined;
		const what = asString(params.what) || undefined;
		const why = asString(params.why) || undefined;
		const key = subtaskKindKey(kind);
		// core_event / 未知 kind：直显 what（+why）原文
		const raw = key === null || kind === 'core_event';
		const themeInSentence =
			kind === 'switch_theme_succeeded' ||
			kind === 'switch_theme_already_set' ||
			kind === 'switch_theme_locked' ||
			kind === 'switch_theme_not_found';
		const message: Message = raw
			? {
					key: 'Web.Log.Kind.core_event',
					params: { what: what ?? kind, ...(why ? { why } : {}) }
				}
			: kind.startsWith('fight_') && typeof params.index === 'number'
				? { key, params: { position: params.index + 1 } }
				: themeInSentence
					? { key, params: [asString(params.theme)] }
					: { key };

		const taskChain = asString(payload.task_chain) || undefined;
		const taskId = asNumber(payload.task_id);
		// subtask 没有 run_source，在入缓冲时关联链，避免切换任务后历史日志改变归属。
		const run = tasksSession.copilotRun;
		const earlyError =
			(kind === 'copilot_file_read_error' || kind === 'copilot_stage_not_supported') &&
			!taskId &&
			(run?.status === 'pending' ||
				(!tasksSession.running && run?.errorCode === 'task_append_failed'));
		const inChain =
			tasksSession.copilotActive && (!taskId || !run?.taskId || taskId === run.taskId);
		this.#push({
			...(isCopilotChain(taskChain) && (inChain || earlyError) ? { run_source: 'tool' } : {}),
			at: toDate(asNumber(payload.ts)),
			level: asLevel(payload.level),
			kind,
			message,
			params,
			...(details ? { details } : {}),
			...(taskChain ? { task_chain: taskChain } : {}),
			...(taskId !== undefined ? { task_id: taskId } : {}),
			...(what ? { what } : {}),
			...(why ? { why } : {})
		});
	}

	#onTaskChain(data: unknown): void {
		if (!isRecord(data)) {
			return;
		}
		const payload = data as Partial<TaskChainPayload>;
		const action = payload.action;
		if (
			action !== 'start' &&
			action !== 'completed' &&
			action !== 'error' &&
			action !== 'stopped' &&
			action !== 'extra'
		) {
			return;
		}
		const taskChain = asString(payload.task_chain) || undefined;
		const taskId = asNumber(payload.task_id);
		const durationMs = asNumber(payload.duration_ms);
		const errorKind = asString(payload.error_kind) || undefined;
		const what = action === 'extra' ? asString(payload.what) || undefined : undefined;
		const why = action === 'extra' ? asString(payload.why) || undefined : undefined;
		const params = action === 'extra' && isRecord(payload.params) ? payload.params : {};
		this.#push({
			at: toDate(asNumber(payload.ts)),
			level: CHAIN_ACTION_LEVELS[action],
			run_source: action === 'extra' && tasksSession.copilotActive ? 'tool' : payload.run_source,
			kind: `task_chain_${action}`,
			message: { key: CHAIN_ACTION_KEYS[action] },
			params,
			action,
			...(taskChain ? { task_chain: taskChain } : {}),
			...(taskId !== undefined ? { task_id: taskId } : {}),
			...(durationMs !== undefined ? { duration_ms: durationMs } : {}),
			...(errorKind ? { error_kind: errorKind } : {}),
			...(what ? { what } : {}),
			...(why ? { why } : {})
		});
	}

	#onCompleted(data: unknown): void {
		if (!isRecord(data)) {
			return;
		}
		const payload = data as Partial<CompletedPayload>;
		const chains = sanitizeChains(payload.chains);
		const finishedTasks = Array.isArray(payload.finished_tasks)
			? payload.finished_tasks.filter((value): value is number => typeof value === 'number')
			: [];
		const taskChain = asString(payload.task_chain) || undefined;
		const taskId = asNumber(payload.task_id);
		const durationMs = asNumber(payload.duration_ms);
		const hasErrors = chains.some((chain) => chain.status === 'error');
		this.#push({
			at: toDate(asNumber(payload.ts)),
			level: hasErrors ? 'warning' : 'success',
			kind: 'completed',
			run_source: payload.run_source,
			message: { key: 'Web.Log.Kind.completed' },
			params: {},
			...(taskChain ? { task_chain: taskChain } : {}),
			...(taskId !== undefined ? { task_id: taskId } : {}),
			...(durationMs !== undefined ? { duration_ms: durationMs } : {}),
			finished_tasks: finishedTasks,
			chains
		});
	}

	#reset(): void {
		this.entries.splice(0, this.entries.length);
	}
}

export const runLog = new RunLogStore();
