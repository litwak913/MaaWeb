#pragma once

#include <cstddef>
#include <optional>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

namespace maaweb::webui::net {

using HttpHeaders = std::vector<std::pair<std::string, std::string>>;

// 与 CurlHttpClient 共用解析规则，不发起网络请求。不返回路径、查询或凭据。
struct HttpUrlParts {
    std::string scheme;
    std::string host;
};
std::optional<HttpUrlParts> http_url_parts(const std::string& url);
bool valid_http_url(const std::string& url);

struct HttpRequest {
    std::string method = "POST"; // GET、HEAD 不带正文；POST、PUT、PATCH、DELETE 可带正文。
    std::string url;
    HttpHeaders headers;
    std::string body;
    int connect_timeout_ms = 5000;
    int total_timeout_ms = 15000;
    std::size_t max_response_bytes = std::size_t { 256 } * 1024;
    bool follow_redirects = false; // 跨主机跳转可能转发自定义头，携带敏感头时保持关闭。
    bool use_environment_proxy = true;
};

enum class HttpError {
    None,
    InvalidRequest,
    Initialization,
    Connection,
    Timeout,
    Cancelled,
    Other,
};

struct HttpResponse {
    bool transport_ok = false; // 已收到响应，含 HTTP 4xx/5xx 和主动截断。
    long status = 0;
    HttpHeaders headers; // 最终响应头，键名小写，保留重复项。
    std::string body;
    bool body_truncated = false; // 仅保留前 max_response_bytes 字节；解析前检查。
    HttpError error_kind = HttpError::None;
    int curl_code = 0; // 诊断用，调用方按 error_kind 分支。
    std::string error; // 可记录的脱敏摘要。
};

class HttpTransport {
public:
    virtual ~HttpTransport() = default;
    // 同步、单次发送；重试和业务成功判定由调用方负责。
    virtual HttpResponse send(const HttpRequest& request, std::stop_token stop = { }) = 0;
};

class CurlHttpClient final : public HttpTransport {
public:
    static bool available();
    HttpResponse send(const HttpRequest& request, std::stop_token stop = { }) override;
};

} // namespace maaweb::webui::net
