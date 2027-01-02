import type { FieldDescriptor } from '$lib/api/types.js';
import type { MessageKey } from '$lib/i18n/index.svelte.js';

export type FieldGroup = 'basic' | 'advanced';

/**
 * 字段联动规则的只读上下文：读取当前参数；缺省时回退 descriptor default
 * （等价于 core 未收到该字段时使用的默认语义）。
 */
export interface FieldRuleContext {
	readonly params: Record<string, unknown>;
	value(name: string): unknown;
	bool(name: string, fallback?: boolean): boolean;
	number(name: string, fallback?: number): number;
	string(name: string, fallback?: string): string;
	includes(name: string, target: unknown): boolean;
}

export function createFieldRuleContext(
	params: Record<string, unknown>,
	fields: readonly FieldDescriptor[]
): FieldRuleContext {
	const defaults = new Map<string, unknown>();
	for (const field of fields) {
		defaults.set(field.name, field.default);
	}
	const value = (name: string): unknown => {
		if (Object.prototype.hasOwnProperty.call(params, name)) {
			return params[name];
		}
		return defaults.get(name);
	};
	return {
		params,
		value,
		bool(name, fallback = false) {
			const current = value(name);
			return typeof current === 'boolean' ? current : fallback;
		},
		number(name, fallback = 0) {
			const current = value(name);
			return typeof current === 'number' && Number.isFinite(current) ? current : fallback;
		},
		string(name, fallback = '') {
			const current = value(name);
			return typeof current === 'string' ? current : fallback;
		},
		includes(name, target) {
			const current = value(name);
			return Array.isArray(current) && current.some((item) => Object.is(item, target));
		}
	};
}

/** 高级字段表：未列出的字段一律归常规，避免 descriptor 升级后字段丢失 */
const ADVANCED_FIELDS: Record<string, ReadonlySet<string>> = {
	StartUp: new Set(),
	Award: new Set(),
	Fight: new Set([
		'DrGrandet',
		'medicine_expire_days',
		'report_to_penguin',
		'penguin_id',
		'report_to_yituliu',
		'yituliu_id'
	]),
	Mall: new Set([
		'buy_first',
		'blacklist',
		'only_buy_discount',
		'reserve_max_credit',
		'force_shopping_if_credit_full'
	]),
	Infrast: new Set([
		'continue_training',
		'dorm_notstationed_enabled',
		'dorm_trust_enabled',
		'reception_message_board',
		'reception_clue_exchange',
		'reception_send_clue',
		'replenish',
		'fiammetta_recovery_enabled',
		'fiammetta_targets',
		'use_pinus_sylvestris',
		'use_perception_information',
		'use_worldly_plight',
		'use_abyssal_hunter'
	]),
	Recruit: new Set([
		'expedite_times',
		'extra_tags_mode',
		'first_tags',
		'refresh',
		'set_time',
		'force_refresh',
		'skip_robot',
		'level3_recruitment_permit_reserve',
		'preserve_tags',
		'report_to_penguin',
		'penguin_id',
		'report_to_yituliu',
		'yituliu_id'
	]),
	Roguelike: new Set([
		'use_support',
		'starts_count',
		'stop_at_final_boss',
		'stop_at_max_level',
		'investment_enabled',
		'investment_with_more_score',
		'investments_count',
		'stop_when_investment_full',
		'refresh_trader_with_dice',
		'use_nonfriend_support',
		'collectible_mode_shopping',
		'collectible_mode_start_list',
		'start_with_elite_two',
		'only_start_with_elite_two',
		'first_floor_foldartal',
		'start_foldartal_list',
		'expected_collapsal_paradigms',
		'monthly_squad_auto_iterate',
		'monthly_squad_check_comms',
		'deep_exploration_auto_iterate',
		'start_with_seed',
		'collectible_mode_roles',
		'collectible_mode_core_char_list',
		'blackflow_strategy',
		'blackflow_start_animals',
		'blackflow_start_rewards',
		'blackflow_start_utopia',
		'blackflow_start_reward_priority'
	])
};

export function fieldGroup(taskType: string, fieldName: string): FieldGroup {
	return ADVANCED_FIELDS[taskType]?.has(fieldName) ? 'advanced' : 'basic';
}

interface FieldRule {
	visible?: (ctx: FieldRuleContext) => boolean;
	disabled?: (ctx: FieldRuleContext) => boolean;
}

const MODE_INFRAST_NORMAL = 0;
const MODE_INFRAST_ROTATION = 20000;
const MODE_INFRAST_CUSTOM = 10000;

const THEME_PHANTOM = 'Phantom';
const THEME_MIZUKI = 'Mizuki';
const THEME_SAMI = 'Sami';
const THEME_JIEGARDEN = 'JieGarden';
const THEME_BLACKFLOW = 'BlackFlow';

const MODE_RL_EXP = 0;
const MODE_RL_INVESTMENT = 1;
const MODE_RL_COLLECTIBLE = 4;
const MODE_RL_CLP_PDS = 5;
const MODE_RL_SQUAD = 6;
const MODE_RL_EXPLORATION = 7;
const MODE_RL_FIND_PLAYTIME = 20001;
const MODE_RL_BLACKFLOW_START_RUN = 30003;

const RULES: Record<string, FieldRule> = {
	// ---- Fight ----
	'Fight.penguin_id': {
		visible: (ctx) => ctx.bool('report_to_penguin')
	},
	'Fight.yituliu_id': {
		visible: (ctx) => ctx.bool('report_to_yituliu')
	},

	// ---- Mall ----
	'Mall.buy_first': { disabled: (ctx) => !ctx.bool('shopping') },
	'Mall.blacklist': { disabled: (ctx) => !ctx.bool('shopping') },
	'Mall.only_buy_discount': { disabled: (ctx) => !ctx.bool('shopping') },
	'Mall.reserve_max_credit': { disabled: (ctx) => !ctx.bool('shopping') },
	'Mall.force_shopping_if_credit_full': { disabled: (ctx) => !ctx.bool('shopping') },
	'Mall.formation_index': { disabled: (ctx) => !ctx.bool('credit_fight') },

	// 月度兑换需要 gui.award 的商店开关。通用表单不直接编辑底层购买参数。
	'Award.green_ticket_floor1': { visible: () => false },
	'Award.green_ticket_floor2_headhunting_permit': { visible: () => false },
	'Award.green_ticket_floor2_recruitment_permit': { visible: () => false },
	'Award.yellow_ticket_headhunting_permit': { visible: () => false },
	'Award.yellow_ticket_module_data_block': { visible: () => false },
	'Award.red_ticket_module_data_block': { visible: () => false },

	// ---- Infrast ----
	'Infrast.filename': {
		visible: (ctx) => ctx.number('mode') === MODE_INFRAST_CUSTOM
	},
	'Infrast.plan_index': {
		visible: (ctx) => ctx.number('mode') === MODE_INFRAST_CUSTOM
	},
	'Infrast.drones': {
		disabled: (ctx) => ctx.number('mode') === MODE_INFRAST_CUSTOM
	},
	'Infrast.fiammetta_recovery_enabled': {
		visible: (ctx) => ctx.number('mode') === MODE_INFRAST_NORMAL
	},
	'Infrast.fiammetta_targets': {
		visible: (ctx) =>
			ctx.number('mode') === MODE_INFRAST_NORMAL && ctx.bool('fiammetta_recovery_enabled')
	},
	'Infrast.use_pinus_sylvestris': {
		visible: (ctx) => ctx.number('mode') === MODE_INFRAST_NORMAL
	},
	'Infrast.use_perception_information': {
		visible: (ctx) => ctx.number('mode') === MODE_INFRAST_NORMAL
	},
	'Infrast.use_worldly_plight': {
		visible: (ctx) => ctx.number('mode') === MODE_INFRAST_NORMAL
	},
	'Infrast.use_abyssal_hunter': {
		visible: (ctx) => ctx.number('mode') === MODE_INFRAST_NORMAL
	},
	'Infrast.threshold': {
		visible: (ctx) => ctx.number('mode') !== MODE_INFRAST_ROTATION
	},
	'Infrast.dorm_trust_enabled': {
		visible: (ctx) => ctx.number('mode') !== MODE_INFRAST_ROTATION
	},
	'Infrast.dorm_notstationed_enabled': {
		visible: (ctx) => ctx.number('mode') !== MODE_INFRAST_ROTATION
	},

	// ---- Recruit ----
	'Recruit.skip_robot': { visible: () => false },
	'Recruit.force_refresh': {
		disabled: (ctx) => !ctx.bool('refresh')
	},
	'Recruit.level3_recruitment_permit_reserve': {
		disabled: (ctx) => !ctx.includes('confirm', 3)
	},
	'Recruit.penguin_id': {
		visible: (ctx) => ctx.bool('report_to_penguin')
	},
	'Recruit.yituliu_id': {
		visible: (ctx) => ctx.bool('report_to_yituliu')
	},

	// ---- Roguelike ----
	'Roguelike.collectible_mode_squad': {
		visible: (ctx) =>
			ctx.number('mode') === MODE_RL_COLLECTIBLE ||
			(ctx.string('theme') === THEME_BLACKFLOW &&
				ctx.number('mode') === MODE_RL_BLACKFLOW_START_RUN)
	},
	'Roguelike.squad': {
		visible: (ctx) => ctx.number('mode') !== MODE_RL_SQUAD
	},
	'Roguelike.roles': {
		visible: (ctx) => ctx.number('mode') !== MODE_RL_SQUAD
	},
	'Roguelike.core_char': {
		visible: (ctx) => ctx.number('mode') !== MODE_RL_SQUAD
	},
	'Roguelike.core_char_list': {
		visible: (ctx) => ctx.number('mode') !== MODE_RL_SQUAD
	},
	'Roguelike.find_playTime_target': {
		visible: (ctx) =>
			ctx.string('theme') === THEME_JIEGARDEN && ctx.number('mode') === MODE_RL_FIND_PLAYTIME
	},
	'Roguelike.refresh_trader_with_dice': {
		visible: (ctx) => ctx.string('theme') === THEME_MIZUKI
	},
	'Roguelike.first_floor_foldartal': {
		visible: (ctx) =>
			ctx.string('theme') === THEME_SAMI && ctx.number('mode') === MODE_RL_COLLECTIBLE
	},
	'Roguelike.start_foldartal_list': {
		visible: (ctx) =>
			ctx.string('theme') === THEME_SAMI && ctx.number('mode') === MODE_RL_COLLECTIBLE
	},
	'Roguelike.expected_collapsal_paradigms': {
		visible: (ctx) => ctx.number('mode') === MODE_RL_CLP_PDS
	},
	'Roguelike.stop_at_final_boss': {
		visible: (ctx) => ctx.number('mode') === MODE_RL_EXP && ctx.string('theme') !== THEME_PHANTOM
	},
	'Roguelike.stop_at_max_level': {
		visible: (ctx) => ctx.number('mode') === MODE_RL_EXP
	},
	'Roguelike.investment_with_more_score': {
		visible: (ctx) =>
			ctx.number('mode') === MODE_RL_INVESTMENT && ctx.string('theme') !== THEME_BLACKFLOW
	},
	'Roguelike.investments_count': {
		visible: (ctx) =>
			ctx.number('mode') === MODE_RL_INVESTMENT && ctx.bool('investment_enabled', true)
	},
	'Roguelike.stop_when_investment_full': {
		visible: (ctx) =>
			ctx.number('mode') === MODE_RL_INVESTMENT && ctx.bool('investment_enabled', true)
	},
	'Roguelike.collectible_mode_shopping': {
		visible: (ctx) => ctx.number('mode') === MODE_RL_COLLECTIBLE
	},
	'Roguelike.collectible_mode_start_list': {
		visible: (ctx) =>
			ctx.number('mode') === MODE_RL_COLLECTIBLE && !ctx.bool('only_start_with_elite_two')
	},
	'Roguelike.start_with_elite_two': {
		visible: (ctx) => ctx.number('mode') === MODE_RL_COLLECTIBLE
	},
	'Roguelike.only_start_with_elite_two': {
		visible: (ctx) => ctx.number('mode') === MODE_RL_COLLECTIBLE && ctx.bool('start_with_elite_two')
	},
	'Roguelike.monthly_squad_auto_iterate': {
		visible: (ctx) => ctx.number('mode') === MODE_RL_SQUAD
	},
	'Roguelike.monthly_squad_check_comms': {
		visible: (ctx) => ctx.number('mode') === MODE_RL_SQUAD && ctx.bool('monthly_squad_auto_iterate')
	},
	'Roguelike.deep_exploration_auto_iterate': {
		visible: (ctx) => ctx.number('mode') === MODE_RL_EXPLORATION
	},
	'Roguelike.start_with_seed': {
		visible: (ctx) => ctx.string('theme') === THEME_JIEGARDEN
	},
	'Roguelike.blackflow_strategy': {
		visible: (ctx) => ctx.string('theme') === THEME_BLACKFLOW && ctx.number('mode') === MODE_RL_EXP
	},
	'Roguelike.blackflow_start_animals': {
		visible: (ctx) =>
			ctx.string('theme') === THEME_BLACKFLOW && ctx.number('mode') === MODE_RL_BLACKFLOW_START_RUN
	},
	'Roguelike.blackflow_start_rewards': {
		visible: (ctx) =>
			ctx.string('theme') === THEME_BLACKFLOW && ctx.number('mode') === MODE_RL_BLACKFLOW_START_RUN
	},
	'Roguelike.blackflow_start_utopia': {
		visible: (ctx) =>
			ctx.string('theme') === THEME_BLACKFLOW && ctx.number('mode') === MODE_RL_BLACKFLOW_START_RUN
	},
	'Roguelike.blackflow_start_reward_priority': {
		visible: (ctx) =>
			ctx.string('theme') === THEME_BLACKFLOW &&
			ctx.number('mode') === MODE_RL_BLACKFLOW_START_RUN &&
			ctx.bool('blackflow_start_utopia')
	},
	'Roguelike.collectible_mode_roles': {
		visible: (ctx) =>
			ctx.string('theme') === THEME_BLACKFLOW && ctx.number('mode') === MODE_RL_BLACKFLOW_START_RUN
	},
	'Roguelike.collectible_mode_core_char_list': {
		visible: (ctx) =>
			ctx.string('theme') === THEME_BLACKFLOW && ctx.number('mode') === MODE_RL_BLACKFLOW_START_RUN
	}
};

export function ruleForKey(taskType: string, fieldName: string): FieldRule | undefined {
	return RULES[`${taskType}.${fieldName}`];
}

export function isFieldVisible(
	taskType: string,
	fieldName: string,
	ctx: FieldRuleContext
): boolean {
	return ruleForKey(taskType, fieldName)?.visible?.(ctx) ?? true;
}

export function isFieldDisabled(
	taskType: string,
	fieldName: string,
	ctx: FieldRuleContext
): boolean {
	return ruleForKey(taskType, fieldName)?.disabled?.(ctx) ?? false;
}

/** 字段帮助文案键（WPF .Tip 优先，WPF 无对应说明时用 Web.Task.Help.*） */
const FIELD_TIP_KEYS: Record<string, Record<string, MessageKey>> = {
	SwitchTheme: {
		themes: 'TaskQueue.SwitchTheme.ThemeName.Tip'
	},
	Award: {
		signinevent: 'TaskQueue.Award.ReceiveSignInEvent.Tip'
	},
	Fight: {
		DrGrandet: 'TaskQueue.Fight.DrGrandet.Tip',
		medicine_expire_days: 'TaskQueue.Fight.MedicineExpireDays.Tip',
		series: 'TaskQueue.Fight.Series.Tip',
		drops: 'TaskQueue.Fight.SpecifiedDrops.Tip'
	},
	Mall: {
		credit_fight: 'Mall.CreditFight.Tip',
		only_buy_discount: 'Mall.OnlyBuyDiscount.Tip',
		reserve_max_credit: 'Mall.ReserveMaxCredit.Tip'
	},
	Infrast: {
		plan_index: 'Infrast.Custom.Plan.Tip',
		facility: 'Infrast.FacilitySelection.Tip',
		threshold: 'Infrast.DormThreshold.Tip',
		dorm_notstationed_enabled: 'Infrast.Dorm.FilterNotStationed.Tip',
		reception_clue_exchange: 'Infrast.Reception.ClueExchange.Tip',
		fiammetta_recovery_enabled: 'Infrast.Fiammetta.Recovery.Tip',
		fiammetta_targets: 'Infrast.Fiammetta.Targets.Tip',
		use_pinus_sylvestris: 'Infrast.UsePinusSylvestris.Tip',
		use_perception_information: 'Infrast.UsePerceptionInformation.Tip',
		use_worldly_plight: 'Infrast.UseWorldlyPlight.Tip',
		use_abyssal_hunter: 'Infrast.UseAbyssalHunter.Tip'
	},
	Recruit: {
		expedite_times: 'Web.Task.Help.Recruit.expedite_times',
		force_refresh: 'Web.Task.Help.Recruit.force_refresh',
		first_tags: 'Recruit.HighPriority.Tip',
		preserve_tags: 'Recruit.PreserveTags.Tip',
		level3_recruitment_permit_reserve: 'Recruit.Level3PermitReserve.Tip',
		skip_robot: 'Web.Task.Help.Recruit.skip_robot'
	},
	Roguelike: {
		core_char: 'Roguelike.StartingCoreChar.Tip',
		core_char_list: 'Web.Task.Help.Roguelike.core_char_list',
		start_with_seed: 'Roguelike.StartWithSeed.Tip',
		expected_collapsal_paradigms: 'Roguelike.CollapseList.Tip',
		first_floor_foldartal: 'Roguelike.Sami.FirstFloorFoldartal.Tip',
		start_foldartal_list: 'Roguelike.Sami.NewSquad2Foldartal.Tip',
		monthly_squad_check_comms: 'Roguelike.MonthlySquad.CheckComms.Tip',
		collectible_mode_shopping: 'Web.Task.Help.Roguelike.collectible_mode_shopping',
		collectible_mode_start_list: 'Web.Task.Help.Roguelike.collectible_mode_start_list',
		blackflow_start_rewards: 'Roguelike.BlackFlow.StartRewards.Tip',
		blackflow_start_utopia: 'Roguelike.BlackFlow.StartUtopia.Tip',
		blackflow_start_reward_priority: 'Roguelike.BlackFlow.StartRewardPriority.Tip'
	}
};

export function fieldTipKey(taskType: string, fieldName: string): MessageKey | null {
	return FIELD_TIP_KEYS[taskType]?.[fieldName] ?? null;
}

/** Roguelike 模式候选项随主题过滤（对齐 WPF UpdateRoguelikeModeList；保留旧值回显） */
const ROGUELIKE_MODES_BY_THEME: Record<string, ReadonlySet<number>> = {
	[THEME_PHANTOM]: new Set([
		MODE_RL_EXP,
		MODE_RL_INVESTMENT,
		MODE_RL_COLLECTIBLE,
		MODE_RL_SQUAD,
		MODE_RL_EXPLORATION
	]),
	[THEME_MIZUKI]: new Set([
		MODE_RL_EXP,
		MODE_RL_INVESTMENT,
		MODE_RL_COLLECTIBLE,
		MODE_RL_SQUAD,
		MODE_RL_EXPLORATION
	]),
	[THEME_SAMI]: new Set([
		MODE_RL_EXP,
		MODE_RL_INVESTMENT,
		MODE_RL_COLLECTIBLE,
		MODE_RL_CLP_PDS,
		MODE_RL_SQUAD,
		MODE_RL_EXPLORATION
	]),
	Sarkaz: new Set([
		MODE_RL_EXP,
		MODE_RL_INVESTMENT,
		MODE_RL_COLLECTIBLE,
		MODE_RL_SQUAD,
		MODE_RL_EXPLORATION
	]),
	[THEME_JIEGARDEN]: new Set([
		MODE_RL_EXP,
		MODE_RL_INVESTMENT,
		MODE_RL_COLLECTIBLE,
		MODE_RL_SQUAD,
		MODE_RL_EXPLORATION,
		MODE_RL_FIND_PLAYTIME
	]),
	[THEME_BLACKFLOW]: new Set([MODE_RL_EXP, MODE_RL_INVESTMENT, MODE_RL_BLACKFLOW_START_RUN])
};

export function fieldEnumValues(
	taskType: string,
	field: FieldDescriptor,
	ctx: FieldRuleContext
): unknown[] {
	const values = field.values ?? [];
	if (taskType === 'Roguelike' && field.name === 'mode') {
		const allowed =
			ROGUELIKE_MODES_BY_THEME[ctx.string('theme')] ?? ROGUELIKE_MODES_BY_THEME[THEME_PHANTOM];
		const current = ctx.value('mode');
		return values.filter(
			(value) => typeof value !== 'number' || allowed.has(value) || value === current
		);
	}
	return values;
}

export const ROGUELIKE_THEME_MAX_DIFFICULTY: Record<string, number> = {
	[THEME_PHANTOM]: 15,
	[THEME_MIZUKI]: 18,
	[THEME_SAMI]: 15,
	Sarkaz: 18,
	[THEME_JIEGARDEN]: 18,
	[THEME_BLACKFLOW]: 16
};

export const ROGUELIKE_DIFFICULTY_MAX_SENTINEL = 2147483647;
