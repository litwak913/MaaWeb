#include "http/http_api.h"
#include "http/http_reply.h"
#include "resources/operator_catalog.h"
#include "resources/recruit_tag_catalog.h"

#include <utility>

namespace maaweb::webui::http {

void bind_resources_api(HttpServerConfig& config, resources::RecruitTagCatalog& tags,
    resources::OperatorCatalog& operators)
{
    config.get_resource_recruit_tags = [&tags] { return json_reply(200, tags.snapshot()); };
    config.get_resource_operators = [&operators] { return json_reply(200, operators.snapshot()); };
    config.get_operator_avatar = [&operators](const std::string& id) {
        auto png = operators.avatar(id);
        if (!png) {
            return error_reply(404, "not_found");
        }
        return ApiReply { 200, std::move(*png), "image/png" };
    };
}

} // namespace maaweb::webui::http
