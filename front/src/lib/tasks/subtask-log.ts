import type { RecruitCombination } from '$lib/api/types.js';
import type { LogEntry } from '$lib/api/run-log.svelte.js';
import { t, tm, type MessageKey } from '$lib/i18n/index.svelte.js';
import { facilityLabelKey } from './param-schema.js';

// MaaWpfGui GetLocalizedWhy + StageDropsTaskPlugin 直接上报的两种错误。
const WHY_KEYS = new Map<string, MessageKey>([
	['recognition error', 'Asst.Recruit.IdentifyTheMistakes'],
	['refresh count reached the limit', 'Asst.Recruit.RefreshLimitReached'],
	['UnknownStage', 'Asst.Drop.PenguinUploadUnknownStage'],
	['NotThreeStars', 'Asst.Drop.PenguinUploadNotThreeStars'],
	['UnknownTimes', 'Asst.Drop.PenguinUploadUnknownTimes'],
	['UnknownDropType', 'Asst.Drop.PenguinUploadUnknownDropType'],
	['UnknownDrops', 'Asst.Drop.PenguinUploadUnknownDrops'],
	['drop recognition error', 'Asst.Drop.RecognitionError'],
	['stage without reward', 'Asst.Fight.TheEx']
]);

function isCount(value: unknown, min = 0): value is number {
	return typeof value === 'number' && Number.isSafeInteger(value) && value >= min;
}

function isRecord(value: unknown): value is Record<string, unknown> {
	return typeof value === 'object' && value !== null && !Array.isArray(value);
}

function text(value: unknown): string {
	return typeof value === 'string' ? value.trim() : '';
}

export interface DropStat {
	id: string;
	name: string;
	furniture: boolean;
	quantity: number;
	addQuantity: number;
}

export function stageDropStats(value: unknown): DropStat[] {
	const stats: DropStat[] = [];
	if (!Array.isArray(value)) return stats;
	for (const item of value) {
		if (!isRecord(item)) continue;
		const name = text(item.itemName);
		// WPF 用家具零件的图标代表家具掉落，名称仍显示「家具」。
		const furniture = name === 'furni';
		const id = furniture ? '3401' : text(item.itemId);
		if (!name && !id) continue;
		stats.push({
			id,
			name: furniture ? t('Asst.Drop.Furniture') : name || id,
			furniture,
			quantity: isCount(item.quantity) ? item.quantity : 0,
			addQuantity: isCount(item.addQuantity) ? item.addQuantity : 0
		});
	}
	return stats.sort((a, b) => b.addQuantity - a.addQuantity || b.quantity - a.quantity);
}

function stringList(value: unknown): string[] {
	return Array.isArray(value) ? value.map(text).filter(Boolean) : [];
}

function starLevel(value: unknown): number {
	return isCount(value, 1) && value <= 6 ? value : 0;
}

function recruitOperators(value: unknown): RecruitCombination['opers'] {
	const opers: RecruitCombination['opers'] = [];
	if (!Array.isArray(value)) return opers;
	for (const oper of value) {
		const data: Record<string, unknown> = isRecord(oper) ? oper : { name: oper };
		const id = text(data.id);
		const name = text(data.name) || id;
		if (name) opers.push({ id, name, level: starLevel(data.level) });
	}
	// 同星级保持 Core 原始顺序（Array#sort 稳定）。
	return opers.sort((a, b) => b.level - a.level);
}

/** Native 顶层 tags 是全部识别项，卡面只展示首组；result 缺失或不可用时退回扁平 tags/opers。 */
export function recruitLogResult(params: LogEntry['params']) {
	const rows: unknown[] = Array.isArray(params.result) ? params.result : [];
	const nativeGroups: RecruitCombination[] = [];
	for (const row of rows) {
		if (!isRecord(row)) continue;
		const tags = stringList(row.tags);
		const opers = recruitOperators(row.opers);
		if (tags.length || opers.length)
			nativeGroups.push({ tags, opers, level: starLevel(row.level) });
	}
	const native = nativeGroups.length > 0;
	const groups: RecruitCombination[] = [...nativeGroups];
	if (!native) {
		const tags = stringList(params.tags);
		const opers = recruitOperators(params.opers);
		if (tags.length || opers.length) groups.push({ tags, opers, level: starLevel(params.level) });
	}
	const level = starLevel(params.level) || groups[0]?.level || 0;
	return {
		level,
		rare: level >= 5,
		tags: groups[0]?.tags ?? [],
		opers: native ? [] : (groups[0]?.opers ?? []),
		groups,
		// 单组且无候选时详情只会重复卡面标签，不开放浮层；开放时必有分组或候选内容。
		hasDetail: groups.length > 1 || groups.some((group) => group.opers.length > 0)
	};
}

export function recruitLogTags({ kind, params }: LogEntry): string[] {
	switch (kind) {
		case 'recruit_tags_detected':
		case 'recruit_tags_selected':
			return stringList(params.tags);
		case 'recruit_special_tag':
		case 'recruit_preserved_tag':
		case 'recruit_robot_tag':
			return stringList([params.tag]);
		default:
			return [];
	}
}

function formatFacility({ facility, index }: LogEntry['params']): string {
	const id = text(facility);
	if (!id) return '';
	const key = facilityLabelKey(id);
	const name = key ? t(key) : id;
	return isCount(index) ? `${name} ${String(index + 1).padStart(2, '0')}` : name;
}

// InfrastProductionTask 识别当前产物和切换成功时使用的名称不同。
const PRODUCT_KEYS = new Map<string, MessageKey>([
	['CombatRecord', 'Web.Log.Infrast.Product.CombatRecord'],
	['MiddleBattleRecord', 'Web.Log.Infrast.Product.MiddleBattleRecord'],
	['PureGold', 'Web.Log.Infrast.Product.PureGold'],
	['OriginStone', 'Web.Log.Infrast.Product.OriginiumShard'],
	['OriginiumShard', 'Web.Log.Infrast.Product.OriginiumShard'],
	['Chip', 'Web.Log.Infrast.Product.Chip'],
	['Money', 'Web.Log.Infrast.Product.Money'],
	['SyntheticJade', 'Web.Log.Infrast.Product.SyntheticJade']
]);

function formatProduct(entry: LogEntry): string {
	const { kind, params, message } = entry;
	const id = text(params.product);
	const key = PRODUCT_KEYS.get(id);
	const product = key ? t(key) : id;
	let label = tm(message);
	if (product && kind === 'product_incorrect') {
		label = t('Web.Log.Infrast.ProductMismatch', { product });
	} else if (product && kind === 'product_changed') {
		label = t('Web.Log.Infrast.ProductChanged', { product });
	} else if (product) {
		label = t('Web.Log.Infrast.ProductError', { message: label, product });
	}
	return [formatFacility(params), formatError(entry, label)].filter(Boolean).join(' · ');
}

function formatRecycleProducts({ params, message }: LogEntry): string {
	const lines = [tm(message)];
	if (!Array.isArray(params.drops)) return lines[0];
	for (const drop of params.drops) {
		if (!isRecord(drop)) continue;
		const name = text(drop.itemName) || text(drop.itemId);
		if (!name) continue;
		lines.push(
			isCount(drop.quantity)
				? t('Web.Log.Infrast.RecycleItem', { name, quantity: drop.quantity })
				: name
		);
	}
	return lines.join('\n');
}

function formatTraining({ kind, params, message }: LogEntry): string {
	const parts = [text(params.operator), text(params.skill)];
	if (isCount(params.level, 1) && params.level <= 3) {
		parts.push(t('Web.Log.Infrast.TrainingLevel', { level: params.level }));
	}
	const time = text(params.time);
	parts.push(
		kind === 'infrast_training_time_left' && time
			? t('Web.Log.Infrast.TrainingTimeLeft', { time })
			: tm(message)
	);
	return parts.filter(Boolean).join(' · ');
}

function formatFightTimes(params: LogEntry['params']): string {
	const { times_finished, series, sanity_cost, finished } = params;
	const parts: string[] = [];
	if (isCount(times_finished)) {
		parts.push(t('Web.Log.Fight.Completed', { count: times_finished }));
	}
	// 达限时 core 也可能上报下一轮的倍率和消耗，但不会实际开战。
	if (finished === true) {
		parts.push(t('Web.Log.Fight.Finished'));
	} else {
		if (isCount(series, 1)) {
			parts.push(t('Web.Log.Fight.Series', { count: series }));
		}
		if (isCount(sanity_cost)) {
			parts.push(t('Web.Log.Fight.Cost', { cost: sanity_cost }));
		}
	}
	return parts.length ? parts.join(' · ') : t('Web.Log.Fight.CountUnavailable');
}

function subtaskErrorLabel({ message, params, what, why }: LogEntry): string {
	const name = typeof params.subtask === 'string' ? params.subtask.trim() : '';
	const label = name ? t('Web.Log.SubtaskFailed', { name }) : tm(message);
	return what?.trim() && what !== name && what !== why ? `${label} · ${what}` : label;
}

function formatError(entry: LogEntry, label = tm(entry.message)): string {
	const { kind, message, why } = entry;
	if (!why?.trim() || (kind === 'drops_recognition_error' && why === 'recognition error')) {
		return label;
	}
	const key = WHY_KEYS.get(why);
	if (key === message.key) {
		return label;
	}
	if (kind === 'check_stage_invalid' && key === 'Asst.Fight.TheEx') {
		return t(key);
	}
	return t('Web.Log.WithReason', { message: label, reason: key ? t(key) : why });
}

// MaaWpfGui LocalizationKeyExtensions.ActionLocalizationKey
const COPILOT_ACTIONS = new Map<string, MessageKey>([
	['BulletTime', 'Copilot.Action.BulletTime'],
	['CheckIfStartOver', 'Copilot.Action.CheckIfStartOver'],
	['Click', 'Copilot.Action.Click'],
	['Deploy', 'Copilot.Action.Deploy'],
	['DrawCard', 'Copilot.Action.DrawCard'],
	['MoveCamera', 'Copilot.Action.MoveCamera'],
	['Output', 'Copilot.Action.Output'],
	['ResetStopwatch', 'Copilot.Action.ResetStopwatch'],
	['Retreat', 'Copilot.Action.Retreat'],
	['SetUnitLocation', 'Copilot.Action.SetUnitLocation'],
	['SkillDaemon', 'Copilot.Action.SkillDaemon'],
	['SkillUsage', 'Copilot.Action.SkillUsage'],
	['Swipe', 'Copilot.Action.Swipe'],
	['SwitchSpeed', 'Copilot.Action.SwitchSpeed'],
	['UseSkill', 'Copilot.Action.UseSkill']
]);

/** 只在渲染时翻译；每条日志独立使用自身的参数，允许 WS 丢帧或中途加入。 */
export function formatSubtask(entry: LogEntry): string {
	const { kind, params, message } = entry;
	const { exec_times, current_sanity, max_sanity, stars } = params;
	const stage = typeof params.stage_code === 'string' ? params.stage_code : '';
	switch (kind) {
		case 'copilot_action': {
			const action = text(params.action);
			const key = COPILOT_ACTIONS.get(action);
			return t('Asst.Copilot.CurrentSteps', [
				key ? t(key) : action || t('Web.Copilot.UnknownAction'),
				text(params.target)
			]).trim();
		}
		case 'copilot_stage_not_supported':
			return t('Asst.Copilot.UnsupportedStages', [text(params.stage_name)]);
		case 'mission_started':
			// StartButton2 / AnnihilationConfirm 的执行次数是轮次，连战时一轮包含多次作战。
			return isCount(exec_times, 1) ? t('Web.Log.Fight.Round', { round: exec_times }) : tm(message);
		case 'stone_used':
			return isCount(exec_times, 1)
				? t('Web.Log.Fight.StoneUsed', { count: exec_times })
				: tm(message);
		case 'sanity_before_stage':
			if (!isCount(current_sanity)) {
				return t('Web.Log.Fight.SanityUnavailable');
			}
			return t('Web.Log.Fight.Sanity', {
				value: isCount(max_sanity, 1) ? `${current_sanity}/${max_sanity}` : current_sanity
			});
		case 'fight_times':
			return formatFightTimes(params);
		case 'stage_queue_mission_completed': {
			const rating = isCount(stars, 1) ? t('Web.Task.Field.StarLevel', { level: stars }) : '';
			return [stage, tm(message), rating].filter(Boolean).join(' · ');
		}
		case 'stage_queue_unable_to_agent':
			return [stage, tm(message)].filter(Boolean).join(' · ');
		case 'enter_facility': {
			const facility = formatFacility(params);
			return facility ? t('Asst.Infrast.ThisFacility') + facility : tm(message);
		}
		case 'product_incorrect':
		case 'product_unknown':
		case 'product_changed':
		case 'product_change_fail':
			return formatProduct(entry);
		case 'infrast_recycle_product':
			return formatRecycleProducts(entry);
		case 'infrast_skipped_weekly_schedule':
			return isCount(params.index)
				? t('Web.Log.Infrast.Skipped', { position: params.index + 1, reason: tm(message) })
				: tm(message);
		case 'infrast_plan_fallback':
			return isCount(params.index)
				? t('Web.Log.Infrast.Fallback', { position: params.index + 1 })
				: tm(message);
		case 'infrast_training_completed':
		case 'infrast_training_time_left':
			return formatTraining(entry);
		case 'infrast_rooms_not_configured':
		case 'infrast_confirm_button':
		case 'not_enough_staff':
			return [formatFacility(params), tm(message)].filter(Boolean).join(' · ');
		case 'award_monthly_green_completed':
		case 'award_monthly_green_underfunded':
			return t(message.key, [t('TaskQueue.Award.MonthlyExchange.GreenTicketStore')]);
		case 'award_monthly_yellow_completed':
		case 'award_monthly_yellow_underfunded':
		case 'award_monthly_yellow_balance_unrecognized':
			return t(message.key, [t('TaskQueue.Award.MonthlyExchange.YellowTicketStore')]);
		case 'award_monthly_red_completed':
		case 'award_monthly_red_underfunded':
			return t(message.key, [t('TaskQueue.Award.MonthlyExchange.RedTicketStore')]);
		case 'credit_full_only_buy_discount':
			return isCount(params.credit)
				? t('Web.Log.Mall.CreditOverflow', { credit: params.credit })
				: tm(message);
		case 'recruit_support_operator':
			return typeof params.name === 'string' && params.name.trim()
				? t('Asst.Recruit.SupportOperator', [params.name])
				: tm(message);
		case 'recruit_tags_refreshed':
			return isCount(params.count)
				? t('Web.Log.Recruit.Refreshed', { count: params.count })
				: tm(message);
		case 'recruit_no_permit':
			if (typeof params.continue !== 'boolean') {
				return tm(message);
			}
			return t(
				params.continue ? 'Asst.Recruit.ContinueRefresh' : 'Asst.Recruit.NoRecruitmentPermit'
			);
		case 'recruit_permit_reserved':
			return isCount(params.current)
				? t('Asst.Recruit.PermitReserved', [params.current])
				: tm(message);
		case 'penguin_upload_skipped':
			return [stage, formatError(entry)].filter(Boolean).join(' · ');
		case 'unknown_task': {
			// WPF 收到 UnknownTask 后会主动停队列，MaaWeb 只报告当前错误。
			const tasks = stringList(params.tasks);
			const label = tasks.length
				? t('Web.Log.UnknownTaskInChain', { tasks: tasks.join(', ') })
				: tm(message);
			return entry.why?.trim()
				? formatError(entry, label)
				: t('Web.Log.UnknownTaskHint', { message: label });
		}
		case 'subtask_error':
			return formatError(entry, subtaskErrorLabel(entry));
		case 'recruit_error':
		case 'drops_recognition_error':
		case 'check_stage_invalid':
		case 'start_game_failed':
		case 'stop_game_failed':
			return formatError(entry);
		default:
			return tm(message);
	}
}
