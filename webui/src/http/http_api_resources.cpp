#include "http/http_api.h"
#include "http/http_reply.h"
#include "resources/infrast_plan_store.h"
#include "resources/item_catalog.h"
#include "resources/operator_catalog.h"
#include "resources/recruit_tag_catalog.h"
#include "resources/stage_catalog.h"

#include <utility>

namespace maaweb::webui::http {

namespace {
    using Json = nlohmann::json;

    bool has_string(const Json& obj, const char* key)
    {
        return obj.contains(key) && obj.at(key).is_string();
    }
} // namespace

void bind_resources_api(HttpServerConfig& config, resources::RecruitTagCatalog& tags,
    resources::OperatorCatalog& operators, resources::ItemCatalog& items,
    resources::StageCatalog& stages, resources::InfrastPlanStore& infrast_plans)
{
    config.get_resource_items = [&items] { return json_reply(200, items.snapshot()); };
    config.get_resource_stages = [&stages] { return json_reply(200, stages.snapshot()); };
    config.get_item_icon = [&items](const std::string& id) {
        auto png = items.icon(id);
        if (!png)
            return error_reply(404, "not_found");
        return ApiReply { 200, std::move(*png), "image/png" };
    };
    config.get_resource_recruit_tags = [&tags] { return json_reply(200, tags.snapshot()); };
    config.get_resource_operators = [&operators] { return json_reply(200, operators.snapshot()); };
    config.get_operator_avatar = [&operators](const std::string& id) {
        auto png = operators.avatar(id);
        if (!png) {
            return error_reply(404, "not_found");
        }
        return ApiReply { 200, std::move(*png), "image/png" };
    };

    // 基建方案目录：列表、详情与导入。目录缺失或文件损坏仍返回 200（部分可用列表）。
    config.get_resource_infrast_plans = [&infrast_plans] {
        return json_reply(200, infrast_plans.snapshot());
    };
    config.get_resource_infrast_plan = [&infrast_plans](const std::string& id) {
        const auto detail = infrast_plans.detail(id);
        if (!detail) {
            return error_reply(404, "not_found");
        }
        return json_reply(200, *detail);
    };
    config.post_resource_infrast_plan = [&infrast_plans](const std::string& body) {
        const auto request = Json::parse(body, nullptr, false);
        if (request.is_discarded()) {
            return error_reply(400, "invalid_json");
        }
        if (!request.is_object() || !has_string(request, "filename")
            || !has_string(request, "content") || request.size() != 2) {
            return error_reply(400, "invalid_infrast_request");
        }
        const auto result = infrast_plans.import_plan(
            request.at("filename").get_ref<const std::string&>(),
            request.at("content").get_ref<const std::string&>());
        if (!result.ok()) {
            if (result.error == "invalid_infrast_plan") {
                return error_reply(400, result.error,
                    { { "field", result.field }, { "reason", result.reason } });
            }
            if (result.error == "infrast_plan_too_large") {
                return error_reply(413, result.error);
            }
            if (result.error == "invalid_infrast_filename") {
                return error_reply(400, result.error);
            }
            return error_reply(500, result.error);
        }
        return json_reply(201, result.summary);
    };
}

} // namespace maaweb::webui::http
