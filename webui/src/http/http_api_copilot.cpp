#include "http/http_api.h"

#include "copilot/copilot_store.h"
#include "http/http_reply.h"
#include "util/path_encoding.h"

namespace maaweb::webui::http {

namespace {
    using Json = nlohmann::json;

    ApiReply job_error(const copilot::Result& result)
    {
        const auto& code = result.error;
        if (code == "invalid_copilot_content")
            return error_reply(400, code, { { "field", result.field }, { "reason", result.reason } });
        if (code == "copilot_too_large")
            return error_reply(413, code);
        if (code == "copilot_not_found")
            return error_reply(404, code);
        if (code == "invalid_copilot_filename")
            return error_reply(400, code);
        return error_reply(500, code);
    }

    bool has_string(const Json& obj, const char* key)
    {
        return obj.contains(key) && obj.at(key).is_string();
    }
} // namespace

void bind_copilot_api(HttpServerConfig& config, const app::DaemonContext& ctx,
    const std::filesystem::path& data_dir)
{
    config.upload_copilot = [data_dir](const std::string& body) {
        const auto request = Json::parse(body, nullptr, false);
        if (request.is_discarded())
            return error_reply(400, "invalid_json");
        if (!has_string(request, "filename") || !has_string(request, "content") || request.size() != 2)
            return error_reply(400, "invalid_copilot_request");
        const auto result = copilot::upload(data_dir, request.at("filename").get_ref<const std::string&>(),
            request.at("content").get_ref<const std::string&>());
        if (!result.ok())
            return job_error(result);
        return json_reply(201, {
                                   { "filename", util::path_to_utf8(result.job.path.filename()) },
                                   { "stage_name", result.job.stage_name },
                                   { "task_type", result.job.task_type },
                               });
    };

    config.start_copilot = [ctx, data_dir](const std::string& body) {
        const auto request = Json::parse(body, nullptr, false);
        if (request.is_discarded())
            return error_reply(400, "invalid_json");
        const bool explicit_type = request.contains("task_type");
        if (!has_string(request, "filename") || request.size() != (explicit_type ? 2u : 1u))
            return error_reply(400, "invalid_copilot_request");
        const auto result = copilot::load(data_dir, request.at("filename").get_ref<const std::string&>());
        if (!result.ok())
            return job_error(result);
        const auto& job = result.job;
        auto type = job.task_type;
        if (explicit_type) {
            if (!has_string(request, "task_type"))
                return error_reply(400, "invalid_copilot_task_type");
            type = request.at("task_type").get<std::string>();
            if ((type != "Copilot" && type != "ParadoxCopilot" && type != "SSSCopilot")
                || (type == "SSSCopilot") != (job.task_type == "SSSCopilot"))
                return error_reply(400, "invalid_copilot_task_type");
        }
        return start_tool(ctx, type, { { "filename", util::path_to_utf8(job.path) } });
    };
}

} // namespace maaweb::webui::http
