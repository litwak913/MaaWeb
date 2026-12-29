#include "bus/event_normalizer.h"

#include "tasks/task_run_tracker.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <optional>
#include <string_view>
#include <utility>

namespace maaweb::webui::bus {

namespace {

    using core::AsstMsg;
    using json = nlohmann::json;

    std::string string_field(const json& object, const char* key)
    {
        if (!object.is_object()) {
            return { };
        }
        const auto it = object.find(key);
        if (it == object.end() || !it->is_string()) {
            return { };
        }
        return it->get<std::string>();
    }

    std::int64_t int_field(const json& object, const char* key)
    {
        if (!object.is_object()) {
            return 0;
        }
        const auto it = object.find(key);
        if (it == object.end() || !it->is_number_integer()) {
            return 0;
        }
        return it->get<std::int64_t>();
    }

    json details_object(const json& raw)
    {
        const auto it = raw.find("details");
        if (it != raw.end() && it->is_object()) {
            return *it;
        }
        return json::object();
    }

    bool mapped_msg(AsstMsg msg)
    {
        switch (msg) {
        case AsstMsg::ConnectionInfo:
        case AsstMsg::TaskChainError:
        case AsstMsg::TaskChainStart:
        case AsstMsg::TaskChainCompleted:
        case AsstMsg::TaskChainExtraInfo:
        case AsstMsg::TaskChainStopped:
        case AsstMsg::SubTaskError:
        case AsstMsg::SubTaskStart:
        case AsstMsg::SubTaskCompleted:
        case AsstMsg::SubTaskExtraInfo:
        case AsstMsg::SubTaskStopped:
        case AsstMsg::AsyncCallInfo:
        case AsstMsg::AllTasksCompleted:
            return true;
        default:
            return false;
        }
    }

    json with_ts(json payload, std::int64_t ts)
    {
        payload["ts"] = ts;
        return payload;
    }

    json make_source(const RawEvent& raw, const json& parsed)
    {
        json source = { { "msg", std::string(core::asst_msg_name(static_cast<AsstMsg>(raw.msg))) } };
        const std::string subtask = string_field(parsed, "subtask");
        if (!subtask.empty()) {
            source["subtask"] = subtask;
        }
        const std::string what = string_field(parsed, "what");
        if (!what.empty()) {
            source["what"] = what;
        }
        return source;
    }

    json make_subtask_payload(const RawEvent& raw, const json& parsed, std::int64_t ts,
        std::string_view kind, std::string_view level, json params)
    {
        return json {
            { "ts", ts },
            { "task_chain", string_field(parsed, "taskchain") },
            { "task_id", int_field(parsed, "taskid") },
            { "kind", kind },
            { "level", level },
            { "params", std::move(params) },
            { "source", make_source(raw, parsed) },
        };
    }

    // ---- SubTaskExtraInfo 精选映射（MVP 六链；kind + level）----
    struct KindLevel {
        const char* kind;
        const char* level;
    };

    std::optional<KindLevel> classify_extra(const std::string& what, const json& parsed)
    {
        if (what == "StageDrops") {
            return KindLevel { "stage_drops", "info" };
        }
        if (what == "SanityBeforeStage") {
            return KindLevel { "sanity_before_stage", "info" };
        }
        if (what == "FightTimes") {
            return KindLevel { "fight_times", "info" };
        }
        if (what == "StageQueueMissionCompleted") {
            return KindLevel { "stage_queue_mission_completed", "info" };
        }
        if (what == "AnnihilationEntryNotFound") {
            return KindLevel { "annihilation_entry_not_found", "info" };
        }
        if (what == "StageQueueUnableToAgent") {
            return KindLevel { "stage_queue_unable_to_agent", "info" };
        }
        if (what == "EnterFacility") {
            return KindLevel { "enter_facility", "info" };
        }
        if (what == "ProductIncorrect") {
            return KindLevel { "product_incorrect", "error" };
        }
        if (what == "ProductUnknown") {
            return KindLevel { "product_unknown", "error" };
        }
        if (what == "ProductChanged") {
            return KindLevel { "product_changed", "info" };
        }
        if (what == "ProductChangeFail") {
            return KindLevel { "product_change_fail", "error" };
        }
        if (what == "InfrastRecycleProduct") {
            return KindLevel { "infrast_recycle_product", "info" };
        }
        if (what == "InfrastConfirmButton") {
            return KindLevel { "infrast_confirm_button", "info" };
        }
        if (what == "InfrastTrainingIdle") {
            return KindLevel { "infrast_training_idle", "info" };
        }
        if (what == "InfrastTrainingCompleted") {
            return KindLevel { "infrast_training_completed", "success" };
        }
        if (what == "InfrastTrainingTimeLeft") {
            return KindLevel { "infrast_training_time_left", "info" };
        }
        if (what == "NotEnoughStaff") {
            return KindLevel { "not_enough_staff", "error" };
        }
        if (what == "CustomInfrastRoomsNotConfigured") {
            return KindLevel { "infrast_rooms_not_configured", "warning" };
        }
        if (what == "RecruitTagsDetected") {
            return KindLevel { "recruit_tags_detected", "info" };
        }
        if (what == "RecruitSpecialTag") {
            return KindLevel { "recruit_special_tag", "info" };
        }
        if (what == "RecruitPreservedTag") {
            return KindLevel { "recruit_preserved_tag", "info" };
        }
        if (what == "RecruitRobotTag") {
            return KindLevel { "recruit_robot_tag", "info" };
        }
        if (what == "RecruitResult") {
            const auto details = parsed.find("details");
            const std::int64_t level
                = details != parsed.end() ? int_field(*details, "level") : 0;
            return KindLevel { "recruit_result", level >= 5 ? "success" : "info" };
        }
        if (what == "RecruitSupportOperator") {
            return KindLevel { "recruit_support_operator", "info" };
        }
        if (what == "RecruitTagsSelected") {
            return KindLevel { "recruit_tags_selected", "info" };
        }
        if (what == "RecruitTagsRefreshed") {
            return KindLevel { "recruit_tags_refreshed", "info" };
        }
        if (what == "RecruitNoPermit") {
            return KindLevel { "recruit_no_permit", "info" };
        }
        if (what == "RecruitPermitReserved") {
            return KindLevel { "recruit_permit_reserved", "info" };
        }
        if (what == "RecruitPermitCountRecognitionFailed") {
            return KindLevel { "recruit_permit_count_failed", "warning" };
        }
        if (what == "CreditFullOnlyBuyDiscount") {
            return KindLevel { "credit_full_only_buy_discount", "info" };
        }
        if (what == "SwitchThemeSkipped") {
            return KindLevel { "switch_theme_skipped", "info" };
        }
        if (what == "SwitchThemeNotFound") {
            return KindLevel { "switch_theme_not_found", "error" };
        }
        return std::nullopt;
    }

    // ---- SubTaskError 精选映射 ----
    struct ErrorClassification {
        const char* kind;
        const char* level;
        bool curated;
    };

    ErrorClassification classify_error(const std::string& subtask, const std::string& what)
    {
        if (subtask == "StartGameTask") {
            return { "start_game_failed", "error", true };
        }
        if (subtask == "StopGameTask") {
            return { "stop_game_failed", "error", true };
        }
        if (subtask == "AutoRecruitTask") {
            return { "recruit_error", "error", true };
        }
        if (subtask == "RecognizeDrops") {
            return { "drops_recognition_error", "error", true };
        }
        if (subtask == "ProcessTask" && what == "UnknownTask") {
            return { "unknown_task", "error", true };
        }
        if (subtask == "CheckStageValid") {
            return { "check_stage_invalid", "error", true };
        }
        if (subtask == "ReportToPenguinStats") {
            return { "penguin_upload_skipped", "warning", true };
        }
        return { "subtask_error", "error", false };
    }

    // ---- ProcessTask 精选节点（仅 curated 节点产生日志卡片，其余高频步骤过滤）----
    struct ProcessKind {
        const char* kind;
        const char* level;
    };

    std::optional<ProcessKind> classify_process_task(
        bool is_start, const std::string& chain, const std::string& task)
    {
        if (is_start) {
            if (task == "OfflineConfirm" || task == "OfflineConfirmAfterBattle") {
                if (chain != "StartUp") {
                    return ProcessKind { "game_drop", "error" };
                }
                return std::nullopt;
            }
            if (chain == "Fight") {
                if (task == "StartButton2" || task == "AnnihilationConfirm") {
                    return ProcessKind { "mission_started", "info" };
                }
                if (task == "StoneConfirm") {
                    return ProcessKind { "stone_used", "info" };
                }
                if (task == "AbandonAction") {
                    return ProcessKind { "acting_command_error", "error" };
                }
                if (task == "FightMissionFailedAndStop") {
                    return ProcessKind { "mission_failed_stop", "error" };
                }
                if (task == "BattleStartAll") {
                    return ProcessKind { "battle_started", "info" };
                }
            }
            if (chain == "Recruit") {
                if (task == "RecruitRefreshConfirm") {
                    return ProcessKind { "recruit_refresh_confirmed", "info" };
                }
                if (task == "RecruitConfirm") {
                    return ProcessKind { "recruit_confirmed", "info" };
                }
            }
            if (chain == "Infrast" && task == "InfrastDormDoubleConfirmButton") {
                return ProcessKind { "dorm_double_confirmed", "info" };
            }
            return std::nullopt;
        }

        if (chain == "Mall") {
            if (task == "StageDrops-Stars-3" || task == "StageDrops-Stars-Adverse") {
                return ProcessKind { "credit_fight_completed", "success" };
            }
            if (task == "VisitLimited" || task == "VisitNextBlack") {
                return ProcessKind { "visit_completed", "info" };
            }
        }
        if (chain == "Infrast" && task == "UnlockClues") {
            return ProcessKind { "clue_exchange_unlocked", "success" };
        }
        return std::nullopt;
    }

    NormalizeOutput make_event(Event event)
    {
        NormalizeOutput output;
        output.kind = NormalizeKind::Event;
        output.event = std::move(event);
        return output;
    }

    NormalizeOutput make_plain(NormalizeKind kind)
    {
        NormalizeOutput output;
        output.kind = kind;
        return output;
    }

} // namespace

std::int64_t system_now_ms()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch())
        .count();
}

EventNormalizer::EventNormalizer(tasks::TaskRunTracker& tracker, NormalizerClock clock)
    : tracker_(tracker)
    , clock_(std::move(clock))
{
}

NormalizeOutput EventNormalizer::normalize(const RawEvent& raw)
{
    const auto msg = static_cast<AsstMsg>(raw.msg);
    if (!mapped_msg(msg)) {
        return make_plain(NormalizeKind::Unmapped);
    }

    json parsed = json::parse(raw.details, nullptr, /*allow_exceptions=*/false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        return make_plain(NormalizeKind::Invalid);
    }

    const std::int64_t ts = clock_ ? clock_() : system_now_ms();

    switch (msg) {
    case AsstMsg::ConnectionInfo:
        return make_event(Event { "connection", with_ts(std::move(parsed), ts) });

    case AsstMsg::AsyncCallInfo:
        return make_event(Event { "async_call", with_ts(std::move(parsed), ts) });

    case AsstMsg::AllTasksCompleted: {
        json payload = {
            { "ts", ts },
            { "task_chain", string_field(parsed, "taskchain") },
            { "task_id", int_field(parsed, "taskid") },
            { "finished_tasks",
                parsed.contains("finished_tasks") && parsed.at("finished_tasks").is_array()
                    ? parsed.at("finished_tasks")
                    : json::array() },
        };
        Event event { "completed", std::move(payload) };
        if (!tracker_.observe(event)) {
            return make_plain(NormalizeKind::Filtered);
        }
        return make_event(std::move(event));
    }

    case AsstMsg::TaskChainError:
    case AsstMsg::TaskChainStart:
    case AsstMsg::TaskChainCompleted:
    case AsstMsg::TaskChainExtraInfo:
    case AsstMsg::TaskChainStopped: {
        const char* action = "start";
        switch (msg) {
        case AsstMsg::TaskChainCompleted:
            action = "completed";
            break;
        case AsstMsg::TaskChainError:
            action = "error";
            break;
        case AsstMsg::TaskChainStopped:
            action = "stopped";
            break;
        case AsstMsg::TaskChainExtraInfo:
            action = "extra";
            break;
        default:
            break;
        }
        json payload = {
            { "action", action },
            { "task_chain", string_field(parsed, "taskchain") },
            { "task_id", int_field(parsed, "taskid") },
            { "ts", ts },
        };
        if (msg == AsstMsg::TaskChainError) {
            const auto details = parsed.find("details");
            if (details != parsed.end() && details->is_object()) {
                const std::string error_kind = string_field(*details, "error");
                if (!error_kind.empty()) {
                    payload["error_kind"] = error_kind;
                }
            }
        } else if (msg == AsstMsg::TaskChainExtraInfo) {
            payload["what"] = string_field(parsed, "what");
            payload["why"] = string_field(parsed, "why");
            json params = json::object();
            for (const auto& [key, value] : parsed.items()) {
                if (key == "taskchain" || key == "taskid" || key == "what" || key == "why") {
                    continue;
                }
                params[key] = value;
            }
            payload["params"] = std::move(params);
        }
        if (msg == AsstMsg::TaskChainCompleted || msg == AsstMsg::TaskChainError
            || msg == AsstMsg::TaskChainStopped) {
            switch_theme_targets_.erase(int_field(parsed, "taskid"));
        }
        Event event { "task_chain", std::move(payload) };
        if (msg != AsstMsg::TaskChainExtraInfo && !tracker_.observe(event)) {
            // 跨轮残留或陈旧终态：归一化阶段直接 Filtered，不广播到前端触发误停
            return make_plain(NormalizeKind::Filtered);
        }
        return make_event(std::move(event));
    }

    case AsstMsg::SubTaskError: {
        const std::string subtask = string_field(parsed, "subtask");
        const std::string what = string_field(parsed, "what");
        if (subtask == "ProcessTask" && what != "UnknownTask") {
            // 对齐 WPF ProcSubTaskError：ProcessTask 探测/分支未命中属 core 正常流程（如 SwitchTheme
            // 翻页找主题），不打错误日志；仅 Mall 最外层 VisitBegin 失败按 WPF 补一条 warning。
            bool mall_visit_begin = false;
            if (string_field(parsed, "taskchain") == "Mall") {
                const auto first_it = parsed.find("first");
                if (first_it != parsed.end() && first_it->is_array()) {
                    mall_visit_begin = std::any_of(first_it->begin(), first_it->end(),
                        [](const json& item) {
                            return item.is_string() && item.get<std::string>() == "VisitBegin";
                        });
                }
            }
            if (!mall_visit_begin) {
                return make_plain(NormalizeKind::Filtered);
            }
            json payload = make_subtask_payload(
                raw, parsed, ts, "mall_visit_ignored", "warning", json::object());
            return make_event(Event { "subtask", std::move(payload) });
        }
        const ErrorClassification classification = classify_error(subtask, what);
        json payload
            = make_subtask_payload(raw, parsed, ts, classification.kind, classification.level, json::object());
        if (classification.curated) {
            json params = details_object(parsed);
            const std::string why = string_field(parsed, "why");
            if (!why.empty()) {
                params["why"] = why;
            }
            payload["params"] = std::move(params);
        } else {
            json params = json::object();
            if (!subtask.empty()) {
                params["subtask"] = subtask;
            }
            if (!what.empty()) {
                params["what"] = what;
            }
            const std::string why = string_field(parsed, "why");
            if (!why.empty()) {
                params["why"] = why;
            }
            payload["params"] = std::move(params);
            payload["details"] = details_object(parsed);
        }
        return make_event(Event { "subtask", std::move(payload) });
    }

    case AsstMsg::SubTaskExtraInfo: {
        const std::string what = string_field(parsed, "what");
        if (const auto curated = classify_extra(what, parsed)) {
            json params = details_object(parsed);
            json payload = make_subtask_payload(
                raw, parsed, ts, curated->kind, curated->level, std::move(params));
            return make_event(Event { "subtask", std::move(payload) });
        }
        // 未知 SubTaskExtraInfo：通用兜底（保留原始 details），避免新 core 事件不可见
        json params = json::object();
        const std::string subtask = string_field(parsed, "subtask");
        spdlog::debug("未知 SubTaskExtraInfo，走 core_event 兜底: subtask={} what={}", subtask, what);
        if (!subtask.empty()) {
            params["subtask"] = subtask;
        }
        if (!what.empty()) {
            params["what"] = what;
        }
        const std::string why = string_field(parsed, "why");
        if (!why.empty()) {
            params["why"] = why;
        }
        json payload = make_subtask_payload(raw, parsed, ts, "core_event", "info", std::move(params));
        payload["details"] = details_object(parsed);
        return make_event(Event { "subtask", std::move(payload) });
    }

    case AsstMsg::SubTaskStart:
    case AsstMsg::SubTaskCompleted: {
        const std::string subtask = string_field(parsed, "subtask");
        if (subtask != "ProcessTask") {
            return make_plain(NormalizeKind::Filtered);
        }
        const json details = details_object(parsed);
        const std::string chain = string_field(parsed, "taskchain");
        const std::string task = string_field(details, "task");
        if (msg == AsstMsg::SubTaskCompleted && chain == "SwitchTheme") {
            const std::int64_t task_id = int_field(parsed, "taskid");
            if (task == "SwitchThemeByNameSelectTheme") {
                const auto result_it = details.find("result");
                switch_theme_targets_[task_id]
                    = (result_it != details.end() && result_it->is_object())
                    ? string_field(*result_it, "text")
                    : std::string();
                return make_plain(NormalizeKind::Filtered);
            }
            std::string theme;
            if (const auto it = switch_theme_targets_.find(task_id);
                it != switch_theme_targets_.end()) {
                theme = it->second;
            }
            const char* kind = nullptr;
            const char* level = "success";
            if (task == "SwitchThemeByNameConfirmTheme") {
                kind = "switch_theme_succeeded";
            } else if (task == "SwitchThemeByNameAlreadySet") {
                kind = "switch_theme_already_set";
            } else if (task == "SwitchThemeByNameLockedTheme") {
                kind = "switch_theme_locked";
                level = "error";
            }
            if (kind != nullptr) {
                json payload = make_subtask_payload(
                    raw, parsed, ts, kind, level, json { { "theme", std::move(theme) } });
                return make_event(Event { "subtask", std::move(payload) });
            }
        }
        const auto curated = classify_process_task(msg == AsstMsg::SubTaskStart, chain, task);
        if (!curated) {
            return make_plain(NormalizeKind::Filtered);
        }
        json payload
            = make_subtask_payload(raw, parsed, ts, curated->kind, curated->level, details);
        return make_event(Event { "subtask", std::move(payload) });
    }

    case AsstMsg::SubTaskStopped:
        // 停止反馈由 task_chain(stopped) 承担，SubTaskStopped 不单独出日志卡片
        return make_plain(NormalizeKind::Filtered);

    default:
        return make_plain(NormalizeKind::Unmapped);
    }
}

} // namespace maaweb::webui::bus
