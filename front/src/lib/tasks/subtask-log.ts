import type { LogEntry } from "$lib/api/run-log.svelte.js";
import { t, tm, type MessageKey } from "$lib/i18n/index.svelte.js";
import { facilityLabelKey } from "./param-schema.js";

// MaaWpfGui GetLocalizedWhy + StageDropsTaskPlugin 直接上报的两种错误。
const WHY_KEYS = new Map<string, MessageKey>([
	["recognition error", "Asst.Recruit.IdentifyTheMistakes"],
	["refresh count reached the limit", "Asst.Recruit.RefreshLimitReached"],
	["UnknownStage", "Asst.Drop.PenguinUploadUnknownStage"],
	["NotThreeStars", "Asst.Drop.PenguinUploadNotThreeStars"],
	["UnknownTimes", "Asst.Drop.PenguinUploadUnknownTimes"],
	["UnknownDropType", "Asst.Drop.PenguinUploadUnknownDropType"],
	["UnknownDrops", "Asst.Drop.PenguinUploadUnknownDrops"],
	["drop recognition error", "Asst.Drop.RecognitionError"],
	["stage without reward", "Asst.Fight.TheEx"],
]);

function isCount(value: unknown, min = 0): value is number {
	return typeof value === "number" && Number.isSafeInteger(value) && value >= min;
}

function tagNames(value: unknown): string[] {
	return Array.isArray(value)
		? value.filter((tag): tag is string => typeof tag === "string" && tag.trim() !== "")
		: [];
}

export function recruitLogTags({ kind, params }: LogEntry): string[] {
	switch (kind) {
		case "recruit_tags_detected":
		case "recruit_tags_selected":
			return tagNames(params.tags);
		case "recruit_special_tag":
		case "recruit_preserved_tag":
		case "recruit_robot_tag":
			return tagNames([params.tag]);
		case "recruit_result":
			// Native 的 level 对应首个组合，顶层 tags 是全部识别项；Stub 直接给出组合。
			return tagNames(Array.isArray(params.result) ? params.result[0]?.tags : params.tags);
		default:
			return [];
	}
}

function formatFacility({ facility, index }: LogEntry["params"]): string {
	if (typeof facility !== "string" || !facility) {
		return "";
	}
	const key = facilityLabelKey(facility);
	const name = key ? t(key) : facility;
	return isCount(index) ? `${name} ${String(index + 1).padStart(2, "0")}` : name;
}

function formatFightTimes(params: LogEntry["params"]): string {
	const { times_finished, series, sanity_cost, finished } = params;
	const parts: string[] = [];
	if (isCount(times_finished)) {
		parts.push(t("Web.Log.Fight.Completed", { count: times_finished }));
	}
	// 达限时 core 也可能上报下一轮的倍率和消耗，但不会实际开战。
	if (finished === true) {
		parts.push(t("Web.Log.Fight.Finished"));
	} else {
		if (isCount(series, 1)) {
			parts.push(t("Web.Log.Fight.Series", { count: series }));
		}
		if (isCount(sanity_cost)) {
			parts.push(t("Web.Log.Fight.Cost", { cost: sanity_cost }));
		}
	}
	return parts.length ? parts.join(" · ") : t("Web.Log.Fight.CountUnavailable");
}

function subtaskErrorLabel({ message, params, what, why }: LogEntry): string {
	const name = typeof params.subtask === "string" ? params.subtask.trim() : "";
	const label = name ? t("Web.Log.SubtaskFailed", { name }) : tm(message);
	return what?.trim() && what !== name && what !== why ? `${label} · ${what}` : label;
}

function formatError(entry: LogEntry): string {
	const { kind, message, why } = entry;
	const label = kind === "subtask_error" ? subtaskErrorLabel(entry) : tm(message);
	if (!why?.trim() || (kind === "drops_recognition_error" && why === "recognition error")) {
		return label;
	}
	const key = WHY_KEYS.get(why);
	if (key === message.key) {
		return label;
	}
	if (kind === "check_stage_invalid" && key === "Asst.Fight.TheEx") {
		return t(key);
	}
	return t("Web.Log.WithReason", { message: label, reason: key ? t(key) : why });
}

/** 只在渲染时翻译；每条日志独立使用自身的参数，允许 WS 丢帧或中途加入。 */
export function formatSubtask(entry: LogEntry): string {
	const { kind, params, message } = entry;
	const { exec_times, current_sanity, max_sanity, stars } = params;
	const stage = typeof params.stage_code === "string" ? params.stage_code : "";
	switch (kind) {
		case "mission_started":
			// StartButton2 / AnnihilationConfirm 的执行次数是轮次，连战时一轮包含多次作战。
			return isCount(exec_times, 1)
				? t("Web.Log.Fight.Round", { round: exec_times })
				: tm(message);
		case "stone_used":
			return isCount(exec_times, 1)
				? t("Web.Log.Fight.StoneUsed", { count: exec_times })
				: tm(message);
		case "sanity_before_stage":
			if (!isCount(current_sanity)) {
				return t("Web.Log.Fight.SanityUnavailable");
			}
			return t("Web.Log.Fight.Sanity", {
				value: isCount(max_sanity, 1) ? `${current_sanity}/${max_sanity}` : current_sanity,
			});
		case "fight_times":
			return formatFightTimes(params);
		case "stage_queue_mission_completed": {
			const rating = isCount(stars, 1) ? t("Web.Task.Field.StarLevel", { level: stars }) : "";
			return [stage, tm(message), rating].filter(Boolean).join(" · ");
		}
		case "stage_queue_unable_to_agent":
			return [stage, tm(message)].filter(Boolean).join(" · ");
		case "recruit_support_operator":
			return typeof params.name === "string" && params.name.trim()
				? t("Asst.Recruit.SupportOperator", [params.name])
				: tm(message);
		case "recruit_tags_refreshed":
			return isCount(params.count)
				? t("Web.Log.Recruit.Refreshed", { count: params.count })
				: tm(message);
		case "recruit_no_permit":
			if (typeof params.continue !== "boolean") {
				return tm(message);
			}
			return t(params.continue ? "Asst.Recruit.ContinueRefresh" : "Asst.Recruit.NoRecruitmentPermit");
		case "recruit_permit_reserved":
			return isCount(params.current)
				? t("Asst.Recruit.PermitReserved", [params.current])
				: tm(message);
		case "not_enough_staff":
			return [formatFacility(params), tm(message)].filter(Boolean).join(" · ");
		case "penguin_upload_skipped":
			return [stage, formatError(entry)].filter(Boolean).join(" · ");
		case "subtask_error":
		case "recruit_error":
		case "drops_recognition_error":
		case "check_stage_invalid":
		case "start_game_failed":
		case "stop_game_failed":
			return formatError(entry);
		default:
			return tm(message);
	}
}
