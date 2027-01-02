#include "bus/event_normalizer.h"
#include "net/http_client.h"

#include <spdlog/spdlog.h>

#include <algorithm>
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

    const json& details_object(const json& raw)
    {
        static const json empty = json::object();
        const auto it = raw.find("details");
        return it != raw.end() && it->is_object() ? *it : empty;
    }

    enum class Category {
        PassThrough,
        Completed,
        Chain,
        SubError,
        SubExtra,
        Process,
        Report,
        Filtered,
    };

    struct MessageRule {
        AsstMsg msg;
        Category category;
        const char* name = nullptr; // 透传事件名或任务链 action
    };

    constexpr MessageRule kMessages[] = {
        { AsstMsg::ReportRequest, Category::Report },
        { AsstMsg::ConnectionInfo, Category::PassThrough, "connection" },
        { AsstMsg::AsyncCallInfo, Category::PassThrough, "async_call" },
        { AsstMsg::AllTasksCompleted, Category::Completed },
        { AsstMsg::TaskChainError, Category::Chain, "error" },
        { AsstMsg::TaskChainStart, Category::Chain, "start" },
        { AsstMsg::TaskChainCompleted, Category::Chain, "completed" },
        { AsstMsg::TaskChainExtraInfo, Category::Chain, "extra" },
        { AsstMsg::TaskChainStopped, Category::Chain, "stopped" },
        { AsstMsg::SubTaskError, Category::SubError },
        { AsstMsg::SubTaskStart, Category::Process },
        { AsstMsg::SubTaskCompleted, Category::Process },
        { AsstMsg::SubTaskExtraInfo, Category::SubExtra },
        { AsstMsg::SubTaskStopped, Category::Filtered },
    };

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

    void fill_subtask_fallback(json& payload, const json& parsed,
        const std::string& subtask, const std::string& what)
    {
        auto& params = payload["params"];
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
        payload["details"] = details_object(parsed);
    }

    // ---- SubTaskExtraInfo 精选映射（MVP 六链；kind + level）----
    struct KindLevel {
        const char* kind;
        const char* level;
    };

    struct ExtraRule {
        std::string_view what;
        KindLevel result;
    };

    constexpr ExtraRule kExtras[] = {
        { "CopilotAction", { "copilot_action", "info" } },
        { "StageDrops", { "stage_drops", "info" } },
        { "SanityBeforeStage", { "sanity_before_stage", "info" } },
        { "FightTimes", { "fight_times", "info" } },
        { "StageQueueMissionCompleted", { "stage_queue_mission_completed", "info" } },
        { "AnnihilationEntryNotFound", { "annihilation_entry_not_found", "info" } },
        { "StageQueueUnableToAgent", { "stage_queue_unable_to_agent", "info" } },
        { "EnterFacility", { "enter_facility", "info" } },
        { "ProductIncorrect", { "product_incorrect", "error" } },
        { "ProductUnknown", { "product_unknown", "error" } },
        { "ProductChanged", { "product_changed", "info" } },
        { "ProductChangeFail", { "product_change_fail", "error" } },
        { "InfrastRecycleProduct", { "infrast_recycle_product", "info" } },
        { "InfrastConfirmButton", { "infrast_confirm_button", "info" } },
        { "InfrastTrainingIdle", { "infrast_training_idle", "info" } },
        { "InfrastTrainingCompleted", { "infrast_training_completed", "success" } },
        { "InfrastTrainingTimeLeft", { "infrast_training_time_left", "info" } },
        { "NotEnoughStaff", { "not_enough_staff", "error" } },
        { "CustomInfrastRoomsNotConfigured", { "infrast_rooms_not_configured", "warning" } },
        { "RecruitTagsDetected", { "recruit_tags_detected", "info" } },
        { "RecruitSpecialTag", { "recruit_special_tag", "info" } },
        { "RecruitPreservedTag", { "recruit_preserved_tag", "info" } },
        { "RecruitRobotTag", { "recruit_robot_tag", "info" } },
        { "RecruitSupportOperator", { "recruit_support_operator", "info" } },
        { "RecruitTagsSelected", { "recruit_tags_selected", "info" } },
        { "RecruitTagsRefreshed", { "recruit_tags_refreshed", "info" } },
        { "RecruitNoPermit", { "recruit_no_permit", "info" } },
        { "RecruitPermitReserved", { "recruit_permit_reserved", "info" } },
        { "RecruitPermitCountRecognitionFailed", { "recruit_permit_count_failed", "warning" } },
        { "CreditFullOnlyBuyDiscount", { "credit_full_only_buy_discount", "info" } },
        { "SwitchThemeSkipped", { "switch_theme_skipped", "info" } },
        { "SwitchThemeNotFound", { "switch_theme_not_found", "error" } },
    };

    std::optional<KindLevel> classify_extra(std::string_view what, const json& details)
    {
        if (what == "RecruitResult") {
            return KindLevel { "recruit_result", int_field(details, "level") >= 5 ? "success" : "info" };
        }
        for (const auto& rule : kExtras) {
            if (rule.what == what) {
                return rule.result;
            }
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
        if (what == "CopilotFileReadError") {
            return { "copilot_file_read_error", "error", true };
        }
        if (what == "CopilotStageNotSupported") {
            return { "copilot_stage_not_supported", "error", true };
        }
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
        if (chain == "Award") {
            if (task == "MonthlyGreenTicketCompleted")
                return ProcessKind { "award_monthly_green_completed", "success" };
            if (task == "MonthlyYellowTicketCompleted")
                return ProcessKind { "award_monthly_yellow_completed", "success" };
            if (task == "MonthlyRedTicketCompleted")
                return ProcessKind { "award_monthly_red_completed", "success" };
            if (task == "MonthlyGreenTicketUnderfunded")
                return ProcessKind { "award_monthly_green_underfunded", "warning" };
            if (task == "MonthlyYellowTicketUnderfunded")
                return ProcessKind { "award_monthly_yellow_underfunded", "warning" };
            if (task == "MonthlyRedTicketUnderfunded")
                return ProcessKind { "award_monthly_red_underfunded", "warning" };
            if (task == "MonthlyYellowTicketBalanceUnrecognized")
                return ProcessKind { "award_monthly_yellow_balance_unrecognized", "warning" };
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

EventNormalizer::EventNormalizer(TaskEventObserver observe, NormalizerClock clock)
    : observe_(std::move(observe))
    , clock_(std::move(clock))
{
}

NormalizeOutput EventNormalizer::operator()(const RawEvent& raw)
{
    const auto msg = static_cast<AsstMsg>(raw.msg);
    const auto rule = std::ranges::find(kMessages, msg, &MessageRule::msg);
    if (rule == std::end(kMessages)) {
        return make_plain(NormalizeKind::Unmapped);
    }

    json parsed = json::parse(raw.details, nullptr, /*allow_exceptions=*/false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        return make_plain(NormalizeKind::Invalid);
    }

    const std::int64_t ts = clock_ ? clock_() : system_now_ms();

    switch (rule->category) {
    case Category::Report: {
        auto subtask = string_field(parsed, "subtask");
        auto url = string_field(parsed, "url");
        const auto parts = net::http_url_parts(url);
        // 未知名称可能是任意文本，不进入日志。
        const bool known = subtask == "ReportToPenguinStats" || subtask == "ReportToYituliu";
        json summary = { { "subtask", known ? subtask : "unknown" },
            { "url_host", parts ? parts->host : "" } };
        json payload = { { "ts", ts }, { "subtask", std::move(subtask) },
            { "url", std::move(url) }, { "body", string_field(parsed, "body") } };
        auto& headers = parsed["headers"];
        payload["headers"] = headers.is_object() ? std::move(headers) : json::object();
        return { NormalizeKind::Internal, { "report.request", std::move(payload) }, std::move(summary) };
    }

    case Category::PassThrough:
        return make_event(Event { rule->name, with_ts(std::move(parsed), ts) });

    case Category::Completed:
    case Category::Chain: {
        const bool completed = rule->category == Category::Completed;
        const auto task_id = int_field(parsed, "taskid");
        json payload = {
            { "task_chain", string_field(parsed, "taskchain") },
            { "task_id", task_id },
            { "ts", ts },
        };
        if (completed) {
            const auto finished = parsed.find("finished_tasks");
            payload["finished_tasks"] = finished != parsed.end() && finished->is_array()
                ? std::move(*finished)
                : json::array();
        } else {
            payload["action"] = rule->name;
        }
        if (msg == AsstMsg::TaskChainError) {
            const auto error_kind = string_field(details_object(parsed), "error");
            if (!error_kind.empty()) {
                payload["error_kind"] = error_kind;
            }
        } else if (msg == AsstMsg::TaskChainExtraInfo) {
            payload["what"] = string_field(parsed, "what");
            payload["why"] = string_field(parsed, "why");
            for (const auto* key : { "taskchain", "taskid", "what", "why", "uuid" }) {
                parsed.erase(key);
            }
            payload["params"] = std::move(parsed);
            return make_event(Event { "task_chain", std::move(payload) });
        }
        if (!completed && msg != AsstMsg::TaskChainStart) {
            switch_theme_targets_.erase(task_id);
        }
        Event event { completed ? "completed" : "task_chain", std::move(payload) };
        if (!observe_(event.type, event.payload)) {
            return make_plain(NormalizeKind::Filtered);
        }
        // 仅已接受的汇总或无 ID 停止才能清空整轮缓存；使用补全前的 ID。
        if (completed || (msg == AsstMsg::TaskChainStopped && task_id <= 0)) {
            switch_theme_targets_.clear();
        }
        return make_event(std::move(event));
    }

    case Category::SubError: {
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
            fill_subtask_fallback(payload, parsed, subtask, what);
        }
        return make_event(Event { "subtask", std::move(payload) });
    }

    case Category::SubExtra: {
        const std::string what = string_field(parsed, "what");
        const auto& details = details_object(parsed);
        if (what == "OperBoxInfo" && string_field(parsed, "taskchain") == "OperBox") {
            // 每次翻页都包含完整干员目录。只交给识别监听者，日志仅记数量。
            const auto id = int_field(parsed, "taskid");
            const bool done = details.contains("done") && details.at("done") == true;
            const auto own = details.find("own_opers");
            const auto count = own != details.end() && own->is_array() ? own->size() : 0;
            json summary = { { "ts", ts }, { "task_id", id }, { "count", count } };
            json payload = { { "task_id", id }, { "task_chain", "OperBox" },
                { "done", done }, { "count", count } };
            if (done && count)
                payload["own_opers"] = std::move(parsed["details"]["own_opers"]);
            return { NormalizeKind::Internal, { "operbox.info", std::move(payload) }, std::move(summary) };
        }
        if (const auto curated = classify_extra(what, details)) {
            json payload = make_subtask_payload(
                raw, parsed, ts, curated->kind, curated->level, details);
            return make_event(Event { "subtask", std::move(payload) });
        }
        // 未知 SubTaskExtraInfo：通用兜底（保留原始 details），避免新 core 事件不可见
        const std::string subtask = string_field(parsed, "subtask");
        spdlog::debug("未知 SubTaskExtraInfo，走 core_event 兜底: subtask={} what={}", subtask, what);
        json payload = make_subtask_payload(raw, parsed, ts, "core_event", "info", json::object());
        fill_subtask_fallback(payload, parsed, subtask, what);
        return make_event(Event { "subtask", std::move(payload) });
    }

    case Category::Process: {
        const std::string subtask = string_field(parsed, "subtask");
        if (subtask != "ProcessTask") {
            return make_plain(NormalizeKind::Filtered);
        }
        const json& details = details_object(parsed);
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

    case Category::Filtered:
        // 停止反馈由 task_chain(stopped) 承担，SubTaskStopped 不单独出日志卡片
        break;
    }
    return make_plain(NormalizeKind::Filtered);
}

} // namespace maaweb::webui::bus
