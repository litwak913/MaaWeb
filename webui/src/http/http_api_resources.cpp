#include "http/http_api.h"

#include "http/http_reply.h"
#include "resources/recruit_tag_catalog.h"

namespace maaweb::webui::http {

void bind_resources_api(HttpServerConfig& config, resources::RecruitTagCatalog& catalog)
{
    config.get_resource_recruit_tags = [&catalog]() -> ConfigReply {
        return json_reply(200, catalog.snapshot());
    };
}

} // namespace maaweb::webui::http
