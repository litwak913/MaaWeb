#include "http/http_reply.h"

#include "tasks/queue_control.h"

namespace maaweb::webui::http {

ApiReply json_reply(int status, const nlohmann::json& body)
{
    return { status, body.dump() };
}

ApiReply error_reply(int status, std::string_view code, nlohmann::json params)
{
    nlohmann::json body { { "error", code } };
    if (params.is_object() && !params.empty()) {
        body["params"] = std::move(params);
    }
    return { status, body.dump() };
}

ApiReply invalid_entry_reply(int status, std::size_t index,
    const std::string& field, const std::string& reason)
{
    return error_reply(status, "invalid_task_entry",
        nlohmann::json {
            { "index", index },
            { "field", field },
            { "reason", reason },
        });
}

ApiReply queue_error_reply(const tasks::QueueControlError& error)
{
    switch (error.kind) {
    case tasks::QueueControlError::Kind::InvalidQueue:
        return error_reply(500, "invalid_task_queue");
    case tasks::QueueControlError::Kind::InvalidEntry:
        return invalid_entry_reply(500, error.index, error.field, error.reason);
    case tasks::QueueControlError::Kind::StructureLocked:
        return error_reply(409, "task_structure_locked");
    case tasks::QueueControlError::Kind::TaskParamsRejected:
        return error_reply(409, "task_params_rejected",
            nlohmann::json {
                { "index", error.index },
                { "type", error.type },
            });
    case tasks::QueueControlError::Kind::InfrastPlan:
        return error_reply(409, "infrast_plan_unavailable",
            nlohmann::json { { "index", error.index } });
    }
    return error_reply(500, "internal");
}

} // namespace maaweb::webui::http
