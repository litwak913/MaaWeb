#include "tasks/queue_control.h"

#include "tasks/task_queue.h"
#include "tasks/task_registry.h"
#include "tasks/task_run_tracker.h"

#include "config/config_store.h"

#include <spdlog/spdlog.h>

#include <utility>

namespace maaweb::webui::tasks {

std::optional<QueueControlError> normalized_current_queue(const nlohmann::json& doc,
    nlohmann::json& out, std::vector<UnknownTaskEntry>* unknown)
{
    const auto queue = doc.find("task_queue");
    if (queue == doc.end() || queue->is_null()) {
        out = nlohmann::json::array();
        if (unknown != nullptr) {
            unknown->clear();
        }
        return std::nullopt;
    }
    if (!queue->is_array()) {
        spdlog::warn("当前配置 task_queue 不是数组");
        return QueueControlError { QueueControlError::Kind::InvalidQueue };
    }
    const TaskContext context { config::doc_client_type(doc), config::doc_is_pc_connection(doc) };
    // 已存队列按 Preserve 读取：未登记类型（UserDataUpdate / DepotMaintain 等）原样保留，
    // 否则整页队列会因一条未知条目不可用。
    QueueValidation validation
        = validate_task_queue(*queue, context, UnknownTaskType::Preserve);
    if (!validation.ok) {
        spdlog::warn("当前配置任务队列无效: index={} field={} reason={}",
            validation.index, validation.field, validation.reason);
        return QueueControlError { QueueControlError::Kind::InvalidEntry,
            validation.index, std::move(validation.field), std::move(validation.reason) };
    }
    for (const UnknownTaskEntry& entry : validation.unknown) {
        spdlog::warn("当前配置含未注册任务类型: index={} type={}（原样保留，不参与执行）",
            entry.index, entry.type);
    }
    if (unknown != nullptr) {
        *unknown = std::move(validation.unknown);
    }
    out = std::move(validation.normalized);
    return std::nullopt;
}

LiveParamUpdates::~LiveParamUpdates()
{
    for (auto it = snapshots_.rbegin(); it != snapshots_.rend(); ++it) {
        try {
            if (it->adapter.set_task_params(it->task_id, it->params)) {
                continue;
            }
        } catch (...) {
            // 单项异常也不能中断其余补偿或覆盖原始请求错误。
        }
        spdlog::error("任务参数回滚失败: index={} task_id={}", it->index, it->task_id);
    }
}

std::vector<std::size_t> LiveParamUpdates::commit()
{
    const auto applied = std::exchange(snapshots_, { });
    std::vector<std::size_t> indices;
    indices.reserve(applied.size());
    for (const auto& item : applied) {
        indices.push_back(item.index);
    }
    return indices;
}

std::optional<QueueControlError> LiveParamUpdates::resolve_target(const TaskRunTracker& tracker,
    std::size_t index, const nlohmann::json& entry, Target& target)
{
    target = { };
    const auto task_id = tracker.active_task_id(index);
    if (!task_id)
        return std::nullopt;
    const auto& type = entry.at("type").get_ref<const std::string&>();
    if (type == "Fight") {
        target.fight = tracker.fight_run(*task_id);
        if (target.fight && !target.fight->accepts(entry))
            return QueueControlError {
                QueueControlError::Kind::TaskParamsRejected, index, { }, { }, type
            };
    }
    if (type == "Recruit") {
        target.expedite_once = tracker.expedite_once(*task_id);
    }
    if (!entry.at("enabled").get<bool>())
        return std::nullopt;
    target.live = true;
    target.task_id = static_cast<core::TaskId>(*task_id);
    return std::nullopt;
}

std::optional<QueueControlError> LiveParamUpdates::dispatch(core::MaaCoreAdapter& adapter,
    std::size_t index, const nlohmann::json& entry, nlohmann::json old_params,
    const TaskContext& context, Target target, const InfrastPlanResolver& infrast,
    const nlohmann::json* old_gui)
{
    if (!target.live)
        return std::nullopt;
    const auto& type = entry.at("type").get_ref<const std::string&>();
    auto params = entry.at("params");
    if (target.fight) {
        target.fight->apply(params);
        target.fight->apply(old_params);
    }
    if (target.expedite_once) {
        // 本轮一次性加急许可不落盘：热更新与回滚都必须继续带上，否则 core 会把它改回关闭。
        params["expedite"] = true;
        old_params["expedite"] = true;
    }
    // core 只接受真实文件路径：下发与回滚快照都展开为绝对路径，绝不把逻辑 ID 发给 core。
    if (type == "Infrast") {
        if (const auto failure = expand_infrast_params(params, infrast)) {
            spdlog::warn("基建方案解析失败，取消热更新: index={} field={} reason={}", index,
                failure->field, failure->reason);
            return QueueControlError { QueueControlError::Kind::InfrastPlan, index,
                failure->field, failure->reason, type };
        }
        if (const auto failure = expand_infrast_params(old_params, infrast)) {
            // 回滚只恢复 core 已受理的旧参数；core 运行中不重读自定义配置，保留原值即可。
            spdlog::warn("基建方案旧参数无法展开，回滚将使用已保存值: index={} field={} reason={}",
                index, failure->field, failure->reason);
        }
    }
    const nlohmann::json* gui = entry.contains("gui") ? &entry.at("gui") : nullptr;
    apply_derived_task_params(type, params, context, gui);
    apply_derived_task_params(type, old_params, context, old_gui);
    snapshots_.push_back({ adapter, index, target.task_id, std::move(old_params) });
    if (!adapter.set_task_params(target.task_id, params)) {
        snapshots_.pop_back();
        spdlog::warn("任务参数热更新被 core 拒绝: index={} type={} task_id={}",
            index, type, target.task_id);
        return QueueControlError {
            QueueControlError::Kind::TaskParamsRejected, index, { }, { }, type
        };
    }
    spdlog::info("任务参数热更新已下发: index={} type={} task_id={}", index, type,
        target.task_id);
    return std::nullopt;
}

std::optional<QueueControlError> LiveParamUpdates::apply_one(core::MaaCoreAdapter& adapter,
    const TaskRunTracker& tracker, std::size_t index, const nlohmann::json& entry,
    nlohmann::json old_params, const TaskContext& context, const InfrastPlanResolver& infrast,
    const nlohmann::json* old_gui)
{
    Target target;
    if (auto error = resolve_target(tracker, index, entry, target))
        return error;
    return dispatch(adapter, index, entry, std::move(old_params), context, std::move(target),
        infrast, old_gui);
}

std::optional<QueueControlError> LiveParamUpdates::apply_one(core::MaaCoreAdapter& adapter,
    const TaskRunTracker& tracker, std::size_t index, const nlohmann::json& entry,
    nlohmann::json old_params, std::string_view client_type, const InfrastPlanResolver& infrast)
{
    return apply_one(adapter, tracker, index, entry, std::move(old_params),
        TaskContext { std::string(client_type), false }, infrast, nullptr);
}

std::optional<QueueControlError> LiveParamUpdates::apply_changes(core::MaaCoreAdapter& adapter,
    const TaskRunTracker& tracker, const nlohmann::json& current_doc,
    const nlohmann::json& incoming_queue, const TaskContext& context,
    const InfrastPlanResolver& infrast)
{
    nlohmann::json current_queue;
    if (auto error = normalized_current_queue(current_doc, current_queue)) {
        return error;
    }
    if (!same_queue_structure(current_queue, incoming_queue)) {
        spdlog::warn("运行中任务队列结构不可变");
        return QueueControlError { QueueControlError::Kind::StructureLocked };
    }
    for (std::size_t index = 0; index < incoming_queue.size(); ++index) {
        const nlohmann::json& incoming = incoming_queue.at(index);
        nlohmann::json& current = current_queue.at(index);
        auto& old_params = current.at("params");
        if (incoming == current) {
            continue;
        }
        Target target;
        if (auto error = resolve_target(tracker, index, incoming, target)) {
            return error;
        }
        if (incoming.at("params") == old_params) {
            continue;
        }
        const nlohmann::json* old_gui = current.contains("gui") ? &current.at("gui") : nullptr;
        if (auto error = dispatch(adapter, index, incoming, std::move(old_params), context,
                std::move(target), infrast, old_gui)) {
            return error;
        }
    }
    return std::nullopt;
}

std::optional<QueueControlError> LiveParamUpdates::apply_changes(core::MaaCoreAdapter& adapter,
    const TaskRunTracker& tracker, const nlohmann::json& current_doc,
    const nlohmann::json& incoming_queue, std::string_view client_type,
    const InfrastPlanResolver& infrast)
{
    return apply_changes(adapter, tracker, current_doc, incoming_queue,
        TaskContext { std::string(client_type), false }, infrast);
}

} // namespace maaweb::webui::tasks
