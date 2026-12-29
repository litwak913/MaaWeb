import type { FieldDescriptor, TaskTypeDescriptor } from "$lib/api/types.js";
import type { MessageKey } from "$lib/i18n/index.svelte.js";

/** 字段标签：优先 WPF 同概念键，无对应概念归 Web.Task.Field.*；未知字段回退字段名 */
const FIELD_LABEL_KEYS: Record<string, Record<string, MessageKey>> = {
	StartUp: {
		account_name: "Connection.AccountSwitch",
		start_game_enabled: "Connection.LaunchClient",
	},
	CloseDown: {},
	SwitchTheme: {
		themes: "Web.Task.Field.SwitchThemes",
	},
	Fight: {
		stage: "TaskQueue.Fight.StageSelect",
		medicine: "TaskQueue.Fight.UseSanityPotion",
		medicine_expire_days: "TaskQueue.Fight.InfiniteExpiringMedicine",
		stone: "TaskQueue.Fight.UseOriginitePrime",
		times: "TaskQueue.Fight.PerformBattles",
		series: "TaskQueue.Fight.Series",
		report_to_penguin: "Web.Task.Field.report_to_penguin",
		penguin_id: "Settings.ThirdParty.PenguinId",
		report_to_yituliu: "Web.Task.Field.report_to_yituliu",
		yituliu_id: "Web.Task.Field.yituliu_id",
		DrGrandet: "TaskQueue.Fight.DrGrandet",
		drops: "TaskQueue.Fight.AssignedMaterial",
	},
	Award: {
		award: "TaskQueue.Award.ReceiveDailyAndWeeklyAward",
		mail: "TaskQueue.Award.ReceiveMail",
		recruit: "Web.Task.Field.award_recruit",
		orundum: "TaskQueue.Award.ReceiveOrundum",
		mining: "TaskQueue.Award.ReceiveMining",
		specialaccess: "TaskQueue.Award.ReceiveSpecialAccess",
		signinevent: "TaskQueue.Award.ReceiveSignInEvent",
	},
	Mall: {
		shopping: "Mall.SocialPtShop",
		visit_friends: "Mall.Visiting",
		buy_first: "Mall.HighPriority",
		blacklist: "Mall.Blacklist",
		only_buy_discount: "Mall.OnlyBuyDiscount",
		reserve_max_credit: "Mall.ReserveMaxCredit",
		force_shopping_if_credit_full: "Mall.ForceShoppingIfCreditFull",
		credit_fight: "Mall.CreditFight",
		formation_index: "Web.Task.Field.formation_index",
	},
	Infrast: {
		mode: "Infrast.Mode",
		facility: "Infrast.FacilitySelection",
		drones: "Infrast.DroneUsage",
		threshold: "Infrast.DormThreshold",
		continue_training: "Infrast.ContinueTraining",
		dorm_notstationed_enabled: "Infrast.Dorm.FilterNotStationed",
		dorm_trust_enabled: "Infrast.Dorm.TrustEnabled",
		reception_message_board: "Infrast.Reception.MessageBoardReceive",
		reception_clue_exchange: "Infrast.Reception.ClueExchange",
		reception_send_clue: "Infrast.Reception.SendClue",
		replenish: "Infrast.OriginiumShardAutoReplenishment",
		filename: "Infrast.Custom.File",
		plan_index: "Infrast.Custom.Plan",
		fiammetta_recovery_enabled: "Infrast.Fiammetta.Recovery",
		fiammetta_targets: "Infrast.Fiammetta.Targets",
		use_pinus_sylvestris: "Infrast.UsePinusSylvestris",
		use_perception_information: "Infrast.UsePerceptionInformation",
		use_worldly_plight: "Infrast.UseWorldlyPlight",
		use_abyssal_hunter: "Infrast.UseAbyssalHunter",
	},
	Recruit: {
		select: "Web.Task.Field.select",
		confirm: "Web.Task.Field.confirm",
		times: "Recruit.MaxTimes",
		expedite: "Recruit.AutoUseExpedited",
		expedite_times: "Web.Task.Field.expedite_times",
		extra_tags_mode: "Recruit.SelectStrategy",
		refresh: "Recruit.AutoRefresh",
		set_time: "Recruit.Recognition.AutoSettingTime",
		force_refresh: "Recruit.ForceRefresh",
		skip_robot: "Web.Task.Field.skip_robot",
		first_tags: "Recruit.HighPriority",
		preserve_tags: "Recruit.PreserveTags",
		level3_recruitment_permit_reserve: "Recruit.Level3PermitReserve",
		recruitment_time: "Web.Task.Field.recruitment_time",
		report_to_penguin: "Web.Task.Field.report_to_penguin",
		penguin_id: "Settings.ThirdParty.PenguinId",
		report_to_yituliu: "Web.Task.Field.report_to_yituliu",
		yituliu_id: "Web.Task.Field.yituliu_id",
	},
	Roguelike: {
		theme: "Roguelike.Theme",
		mode: "Roguelike.Strategy",
		difficulty: "Roguelike.Difficulty",
		squad: "Roguelike.StartingSquad",
		roles: "Roguelike.StartingRoles",
		core_char: "Roguelike.StartingCoreChar",
		use_support: "Web.Task.Field.use_support",
		core_char_list: "Web.Task.Field.core_char_list",
		starts_count: "Roguelike.StartTimesLimit",
		stop_at_final_boss: "Web.Task.Field.stop_at_final_boss",
		stop_at_max_level: "Roguelike.StopAtMaxLevel",
		investment_enabled: "Roguelike.InvestmentEnabled",
		investment_with_more_score: "Roguelike.InvestmentWithMoreScore",
		investments_count: "Web.Task.Field.investments_count",
		stop_when_investment_full: "Roguelike.StopOnGoldLimit",
		refresh_trader_with_dice: "Roguelike.RefreshTraderWithDice",
		start_foldartal_list: "Web.Task.Field.start_foldartal_list",
		collectible_mode_shopping: "Roguelike.CollectibleMode.Shopping",
		collectible_mode_start_list: "Web.Task.Field.collectible_mode_start_list",
		first_floor_foldartal: "Roguelike.Sami.FirstFloorFoldartal",
		start_with_elite_two: "Roguelike.StartWithEliteTwo",
		only_start_with_elite_two: "Roguelike.OnlyStartWithEliteTwo",
		collectible_mode_squad: "Roguelike.CollectibleMode.Squad",
		collectible_mode_roles: "Web.Task.Field.collectible_mode_roles",
		collectible_mode_core_char_list: "Web.Task.Field.collectible_mode_core_char_list",
		monthly_squad_auto_iterate: "Roguelike.MonthlySquad.AutoIterate",
		monthly_squad_check_comms: "Roguelike.MonthlySquad.CheckComms",
		deep_exploration_auto_iterate: "Roguelike.DeepExploration.AutoIterate",
		find_playTime_target: "Roguelike.FindPlaytimeTarget",
		expected_collapsal_paradigms: "Roguelike.CollapseList",
		use_nonfriend_support: "Roguelike.UseNonFriendSupport",
		start_with_seed: "Roguelike.StartWithSeed",
		blackflow_strategy: "Roguelike.BlackFlow.Ending",
		blackflow_start_animals: "Web.Task.Field.blackflow_start_animals",
		blackflow_start_rewards: "Roguelike.BlackFlow.StartRewards",
		blackflow_start_utopia: "Roguelike.BlackFlow.StartUtopia",
		blackflow_start_reward_priority: "Roguelike.BlackFlow.StartRewardPriority",
	},
};

export function fieldLabelKey(taskType: string, fieldName: string): MessageKey | null {
	return FIELD_LABEL_KEYS[taskType]?.[fieldName] ?? null;
}

export function fieldPlaceholderKey(taskType: string, fieldName: string): MessageKey | null {
	if (taskType === "Roguelike" && fieldName === "squad") {
		return "Web.Task.Field.SquadPlaceholder";
	}
	return null;
}

/** 已知枚举字段的取值标签（复用 WPF 文案；未登记值回退原值显示） */
export function enumValueLabelKey(
	taskType: string,
	fieldName: string,
	value: unknown,
): MessageKey | null {
	if (taskType === "Infrast" && fieldName === "mode") {
		if (value === 0) return "Infrast.Mode.Normal";
		if (value === 10000) return "Infrast.Mode.Rotation";
		if (value === 20000) return "Infrast.Mode.Custom";
		return null;
	}
	if (taskType === "Recruit" && fieldName === "extra_tags_mode") {
		switch (value) {
			case 0:
				return "Recruit.SelectStrategy.DefaultNoExtraTags";
			case 1:
				return "Recruit.SelectStrategy.ExtraTags";
			case 2:
				return "Recruit.SelectStrategy.ExtraOnlyRareTags";
			default:
				return null;
		}
	}
	if (taskType === "Infrast" && fieldName === "drones") {
		switch (value) {
			case "_NotUse":
				return "Infrast.Drones.NotUse";
			case "Money":
				return "Infrast.Drones.Money";
			case "SyntheticJade":
				return "Infrast.Drones.SyntheticJade";
			case "CombatRecord":
				return "Infrast.Drones.CombatRecord";
			case "PureGold":
				return "Infrast.Drones.PureGold";
			case "OriginStone":
				return "Infrast.Drones.OriginStone";
			case "Chip":
				return "Infrast.Drones.Chip";
			default:
				return null;
		}
	}
	if (taskType === "Roguelike" && fieldName === "mode") {
		switch (value) {
			case 0:
				return "Roguelike.Strategy.Exp";
			case 1:
				return "Roguelike.Strategy.Gold";
			case 4:
				return "Roguelike.Strategy.LastReward";
			case 5:
				return "Roguelike.Strategy.Collapse";
			case 6:
				return "Roguelike.Strategy.MonthlySquad";
			case 7:
				return "Roguelike.Strategy.DeepExploration";
			case 10001:
				return "Web.Task.Field.RoguelikeMode.FastPass";
			case 20001:
				return "Roguelike.Strategy.FindPlaytime";
			case 30001:
				return "Web.Task.Field.RoguelikeMode.BlackFlowBabyAnimal";
			case 30003:
				return "Roguelike.BlackFlow.Strategy.StartRun";
			default:
				return null;
		}
	}
	if (taskType === "Roguelike" && fieldName === "theme") {
		switch (value) {
			case "Phantom":
				return "Roguelike.Theme.Phantom";
			case "Mizuki":
				return "Roguelike.Theme.Mizuki";
			case "Sami":
				return "Roguelike.Theme.Sami";
			case "Sarkaz":
				return "Roguelike.Theme.Sarkaz";
			case "JieGarden":
				return "Roguelike.Theme.JieGarden";
			case "BlackFlow":
				return "Roguelike.Theme.BlackFlow";
			default:
				return null;
		}
	}
	return null;
}

export function enumValueKey(value: unknown): string {
	return value === undefined ? "__undefined__" : (JSON.stringify(value) ?? "__undefined__");
}

export function enumValueLabel(
	taskType: string,
	fieldName: string,
	value: unknown,
	translate: (key: MessageKey) => string,
): string {
	const key = enumValueLabelKey(taskType, fieldName, value);
	if (key) {
		return translate(key);
	}
	return typeof value === "string" ? value : JSON.stringify(value);
}

/** Fight.stage 特化：前端内置常用关卡集（不随资源热更） */
export interface StageOption {
	value: string;
	labelKey?: MessageKey;
	showCode?: boolean;
}

export interface StageGroup {
	labelKey: MessageKey;
	options: readonly StageOption[];
}

export const STAGE_DEFAULT_VALUE = "";

export const STAGE_GROUPS: readonly StageGroup[] = [
	{
		labelKey: "Web.Task.Stage.Group.Main",
		options: [
			{ value: "1-7", labelKey: "TaskQueue.Stage.1-7" },
			{ value: "R8-11" },
			{ value: "12-17-HARD" },
		],
	},
	{
		labelKey: "Web.Task.Stage.Group.Resource",
		options: [
			{ value: "CE", labelKey: "TaskQueue.Stage.CE", showCode: true },
			{ value: "LS", labelKey: "TaskQueue.Stage.LS", showCode: true },
			{ value: "CA", labelKey: "TaskQueue.Stage.CA", showCode: true },
			{ value: "AP", labelKey: "TaskQueue.Stage.AP", showCode: true },
			{ value: "SK", labelKey: "TaskQueue.Stage.SK", showCode: true },
			{ value: "PR-A-1", labelKey: "TaskQueue.Stage.PR-A-1", showCode: true },
			{ value: "PR-A-2", labelKey: "TaskQueue.Stage.PR-A-2", showCode: true },
			{ value: "PR-B-1", labelKey: "TaskQueue.Stage.PR-B-1", showCode: true },
			{ value: "PR-B-2", labelKey: "TaskQueue.Stage.PR-B-2", showCode: true },
			{ value: "PR-C-1", labelKey: "TaskQueue.Stage.PR-C-1", showCode: true },
			{ value: "PR-C-2", labelKey: "TaskQueue.Stage.PR-C-2", showCode: true },
			{ value: "PR-D-1", labelKey: "TaskQueue.Stage.PR-D-1", showCode: true },
			{ value: "PR-D-2", labelKey: "TaskQueue.Stage.PR-D-2", showCode: true },
		],
	},
	{
		labelKey: "Web.Task.Stage.Group.Annihilation",
		options: [
			{ value: "Annihilation", labelKey: "TaskQueue.Annihilation.Mode" },
			{
				value: "Chernobog@Annihilation",
				labelKey: "TaskQueue.Annihilation.Chernobog",
			},
			{
				value: "LungmenOutskirts@Annihilation",
				labelKey: "TaskQueue.Annihilation.LungmenOutskirts",
			},
			{
				value: "LungmenDowntown@Annihilation",
				labelKey: "TaskQueue.Annihilation.LungmenDowntown",
			},
		],
	},
];

export const STAGE_VALUES: ReadonlySet<string> = new Set([
	STAGE_DEFAULT_VALUE,
	...STAGE_GROUPS.flatMap((group) => group.options.map((option) => option.value)),
]);

export function stageOptionLabel(
	option: StageOption,
	translate: (key: MessageKey) => string,
): string {
	const label = option.labelKey ? translate(option.labelKey) : option.value;
	if (option.showCode && label !== option.value) {
		return `${option.value} · ${label}`;
	}
	return label;
}

/** Infrast.facility 特化：设施取值与 WPF 顺序（正常模式固定顺序） */
export interface FacilityOption {
	value: string;
	labelKey: MessageKey;
}

export const FACILITY_OPTIONS: readonly FacilityOption[] = [
	{ value: "Power", labelKey: "Infrast.Room.Power" },
	{ value: "Office", labelKey: "Infrast.Room.Office" },
	{ value: "Control", labelKey: "Infrast.Room.Control" },
	{ value: "Mfg", labelKey: "Infrast.Room.Mfg" },
	{ value: "Trade", labelKey: "Infrast.Room.Trade" },
	{ value: "Reception", labelKey: "Infrast.Room.Reception" },
	{ value: "Recycle", labelKey: "Infrast.Room.Recycle" },
	{ value: "Dorm", labelKey: "Infrast.Room.Dorm" },
	{ value: "Processing", labelKey: "Infrast.Room.Processing" },
	{ value: "Training", labelKey: "Infrast.Room.Training" },
	{ value: "AssistantChange", labelKey: "Infrast.Room.AssistantChange" },
];

const FACILITY_LABEL_KEYS = new Map(
	FACILITY_OPTIONS.map((option) => [option.value, option.labelKey] as const),
);

export function facilityLabelKey(value: string): MessageKey | null {
	return FACILITY_LABEL_KEYS.get(value) ?? null;
}

/** 服务端字段级校验 reason → 本地化键（与 Web.Error.TaskReason.* 对齐） */
const REASON_KEYS: Record<string, MessageKey> = {
	missing_field: "Web.Error.TaskReason.MissingField",
	invalid_type: "Web.Error.TaskReason.InvalidType",
	invalid_field: "Web.Error.TaskReason.InvalidField",
	invalid_range: "Web.Error.TaskReason.InvalidRange",
	invalid_enabled: "Web.Error.TaskReason.InvalidEnabled",
	invalid_params_type: "Web.Error.TaskReason.InvalidParamsType",
	unknown_type: "Web.Error.TaskReason.UnknownType",
};

export function taskReasonKey(reason: string): MessageKey {
	return REASON_KEYS[reason] ?? "Web.Error.TaskReason.Unknown";
}

export interface TaskFieldIssue {
	field: string;
	reason: MessageKey;
}

function jsonValuesEqual(a: unknown, b: unknown): boolean {
	if (Object.is(a, b)) {
		return true;
	}
	if (Array.isArray(a) && Array.isArray(b)) {
		return (
			a.length === b.length && a.every((item, index) => jsonValuesEqual(item, b[index]))
		);
	}
	if (
		a !== null &&
		b !== null &&
		typeof a === "object" &&
		typeof b === "object" &&
		!Array.isArray(a) &&
		!Array.isArray(b)
	) {
		const left = a as Record<string, unknown>;
		const right = b as Record<string, unknown>;
		const keys = Object.keys(left);
		return (
			keys.length === Object.keys(right).length &&
			keys.every(
				(key) =>
					Object.prototype.hasOwnProperty.call(right, key) &&
					jsonValuesEqual(left[key], right[key]),
			)
		);
	}
	return false;
}

function validateField(
	taskType: string,
	field: FieldDescriptor,
	value: unknown,
): MessageKey | null {
	// Recruit.select/confirm 描述符 kind=json，但 core 实际要求数字数组（星级）
	if (
		taskType === "Recruit" &&
		(field.name === "select" || field.name === "confirm")
	) {
		if (value === undefined) {
			return field.required ? "Web.Error.TaskReason.MissingField" : null;
		}
		if (
			!Array.isArray(value) ||
			!value.every((item) => typeof item === "number" && Number.isFinite(item))
		) {
			return "Web.Error.TaskReason.InvalidType";
		}
		return null;
	}

	if (value === undefined) {
		return field.required ? "Web.Error.TaskReason.MissingField" : null;
	}

	if (taskType === "Recruit" && field.name === "recruitment_time") {
		if (!value || typeof value !== "object" || Array.isArray(value)) {
			return "Web.Error.TaskReason.InvalidType";
		}
		const times = value as Record<string, unknown>;
		return ["3", "4", "5", "6"].some((level) => level in times && !Number.isInteger(times[level]))
			? "Web.Error.TaskReason.InvalidType" : null;
	}

	switch (field.kind) {
		case "string":
			if (typeof value !== "string") {
				return "Web.Error.TaskReason.InvalidType";
			}
			if (field.required && value.trim() === "") {
				return "Web.Error.TaskReason.MissingField";
			}
			return null;
		case "int":
			if (typeof value !== "number" || !Number.isInteger(value)) {
				return "Web.Error.TaskReason.InvalidType";
			}
			break;
		case "number":
			if (typeof value !== "number" || !Number.isFinite(value)) {
				return "Web.Error.TaskReason.InvalidType";
			}
			break;
		case "bool":
			if (typeof value !== "boolean") {
				return "Web.Error.TaskReason.InvalidType";
			}
			return null;
		case "enum":
			if (!(field.values ?? []).some((candidate) => jsonValuesEqual(candidate, value))) {
				return "Web.Error.TaskReason.InvalidField";
			}
			return null;
		case "string_array":
			if (
				!Array.isArray(value) ||
				!value.every((item) => typeof item === "string")
			) {
				return "Web.Error.TaskReason.InvalidType";
			}
			if (field.required && value.length === 0) {
				return "Web.Error.TaskReason.MissingField";
			}
			return null;
		case "json":
			return null;
	}

	if (field.kind === "int" || field.kind === "number") {
		const numeric = value as number;
		if (
			(field.min !== undefined && numeric < field.min) ||
			(field.max !== undefined && numeric > field.max)
		) {
			return "Web.Error.TaskReason.InvalidRange";
		}
	}
	return null;
}

/**
 * 前端预检：按 descriptor 校验已知字段（未知 params 键透传不拦）。
 * required 的字符串数组额外把空数组视为缺失；公招星级允许空数组。
 */
export function validateTaskEntry(
	descriptor: TaskTypeDescriptor,
	params: Record<string, unknown>,
): TaskFieldIssue[] {
	const issues: TaskFieldIssue[] = [];
	for (const field of descriptor.fields) {
		const reason = validateField(descriptor.type, field, params[field.name]);
		if (reason) {
			issues.push({ field: field.name, reason });
		}
	}
	return issues;
}
