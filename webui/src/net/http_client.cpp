#include "net/http_client.h"

#include "main/version.h"

#include <curl/curl.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <string_view>

namespace maaweb::webui::net {

namespace {

    struct CurlRuntime {
        const CURLcode result = curl_global_init(CURL_GLOBAL_DEFAULT);

        ~CurlRuntime()
        {
            if (result == CURLE_OK)
                curl_global_cleanup();
        }
    };

    CURLcode curl_runtime()
    {
        static const CurlRuntime runtime;
        return runtime.result;
    }

    std::string error_summary(CURLcode code, const std::string& origin)
    {
        // curl 的详细错误缓冲可能包含完整 URL，摘要仅用固定错误文本和已解析的主机。
        std::string message = curl_easy_strerror(code);
        if (!origin.empty())
            message += " (" + origin + ")";
        return message;
    }

    HttpResponse failure(HttpError kind, CURLcode code, const std::string& origin = { })
    {
        HttpResponse response;
        response.error_kind = kind;
        response.curl_code = code;
        response.error = error_summary(code, origin);
        return response;
    }

    HttpError classify(CURLcode code)
    {
        switch (code) {
        case CURLE_COULDNT_CONNECT:
            return HttpError::Connection;
        case CURLE_OPERATION_TIMEDOUT:
            return HttpError::Timeout;
        case CURLE_ABORTED_BY_CALLBACK:
            return HttpError::Cancelled;
        case CURLE_UNSUPPORTED_PROTOCOL:
        case CURLE_URL_MALFORMAT:
            return HttpError::InvalidRequest;
        default:
            return HttpError::Other;
        }
    }

    bool valid_header(std::string_view name, std::string_view value)
    {
        constexpr std::string_view token = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!#$%&'*+-.^_`|~";
        return !name.empty() && name.find_first_not_of(token) == std::string_view::npos
            && std::none_of(value.begin(), value.end(), [](unsigned char c) {
                   return (c < 0x20 && c != '\t') || c == 0x7f;
               });
    }

    std::string url_part(CURLU* url, CURLUPart part)
    {
        char* raw = nullptr;
        if (curl_url_get(url, part, &raw, 0) != CURLUE_OK)
            return { };
        std::unique_ptr<char, decltype(&curl_free)> value(raw, curl_free);
        return value.get();
    }

    using UrlHandle = std::unique_ptr<CURLU, decltype(&curl_url_cleanup)>;

    CURLcode parse_url(CURLU* url, const std::string& text, std::string& scheme, std::string& host)
    {
        const auto colon = text.find(':');
        if (colon == std::string::npos || text.compare(colon, 3, "://") != 0
            || text.find_first_of("/?#", colon + 3) == colon + 3
            || text.find('\0') != std::string::npos
            || curl_url_set(url, CURLUPART_URL, text.c_str(), CURLU_DISALLOW_USER) != CURLUE_OK) {
            return CURLE_URL_MALFORMAT;
        }
        scheme = url_part(url, CURLUPART_SCHEME);
        host = url_part(url, CURLUPART_HOST);
        if ((scheme != "http" && scheme != "https") || host.empty())
            return CURLE_UNSUPPORTED_PROTOCOL;
        return CURLE_OK;
    }

    struct Transfer {
        std::size_t limit;
        HttpResponse response;
    };

    // 不用 MAXFILESIZE 提前拒绝大 Content-Length：定长和分块响应都应保留相同的前缀。
    std::size_t write_body(char* data, std::size_t size, std::size_t count, void* context) noexcept
    {
        auto& transfer = *static_cast<Transfer*>(context);
        auto& response = transfer.response;
        const auto bytes = size * count;
        const auto available = transfer.limit - response.body.size();
        try {
            response.body.append(data, std::min(bytes, available));
        } catch (...) {
            return CURL_WRITEFUNC_ERROR;
        }
        if (bytes > available) {
            response.body_truncated = true;
            return CURL_WRITEFUNC_ERROR;
        }
        return bytes;
    }

    int check_stop(void* context, curl_off_t, curl_off_t, curl_off_t, curl_off_t) noexcept
    {
        return static_cast<const std::stop_token*>(context)->stop_requested() ? 1 : 0;
    }

    // libcurl 的 -1 指向最后一次请求；排除代理 CONNECT、1xx、中间跳转和 trailer。
    HttpHeaders response_headers(CURL* handle)
    {
        HttpHeaders headers;
        curl_header* header = nullptr;
        while ((header = curl_easy_nextheader(handle, CURLH_HEADER, -1, header))) {
            auto& entry = headers.emplace_back(header->name, header->value);
            for (char& c : entry.first) {
                if (c >= 'A' && c <= 'Z')
                    c += 'a' - 'A';
            }
        }
        return headers;
    }

} // namespace

bool CurlHttpClient::available()
{
    return curl_runtime() == CURLE_OK;
}

std::optional<HttpUrlParts> http_url_parts(const std::string& text)
{
    if (!CurlHttpClient::available())
        return std::nullopt;
    UrlHandle url(curl_url(), curl_url_cleanup);
    HttpUrlParts parts;
    if (!url || parse_url(url.get(), text, parts.scheme, parts.host) != CURLE_OK)
        return std::nullopt;
    return parts;
}

bool valid_http_url(const std::string& text)
{
    return http_url_parts(text).has_value();
}

HttpResponse CurlHttpClient::send(const HttpRequest& request, std::stop_token stop)
{
    if (const auto code = curl_runtime(); code != CURLE_OK)
        return failure(HttpError::Initialization, code);
    if (stop.stop_requested())
        return failure(HttpError::Cancelled, CURLE_ABORTED_BY_CALLBACK);

    const auto& method = request.method;
    const bool custom = method == "PUT" || method == "PATCH" || method == "DELETE";
    if ((!custom && method != "GET" && method != "HEAD" && method != "POST")
        || ((method == "GET" || method == "HEAD") && !request.body.empty())
        || request.connect_timeout_ms <= 0 || request.total_timeout_ms <= 0) {
        return failure(HttpError::InvalidRequest, CURLE_BAD_FUNCTION_ARGUMENT);
    }

    UrlHandle url(curl_url(), curl_url_cleanup);
    if (!url)
        return failure(HttpError::Initialization, CURLE_OUT_OF_MEMORY);
    std::string scheme, host;
    if (const auto code = parse_url(url.get(), request.url, scheme, host); code != CURLE_OK)
        return failure(HttpError::InvalidRequest, code);
    const auto origin = scheme + "://" + host;

    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(nullptr, curl_slist_free_all);
    for (const auto& [name, value] : request.headers) {
        if (!valid_header(name, value))
            return failure(HttpError::InvalidRequest, CURLE_BAD_FUNCTION_ARGUMENT, origin);
        // libcurl 用 "Name;" 表示发送空值，"Name:" 则会删除该头。
        const auto line = value.empty() ? name + ";" : name + ": " + value;
        auto* list = curl_slist_append(headers.get(), line.c_str());
        if (!list)
            return failure(HttpError::Initialization, CURLE_OUT_OF_MEMORY, origin);
        headers.release();
        headers.reset(list);
    }

    Transfer transfer { request.max_response_bytes, { } };
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), curl_easy_cleanup);
    if (!handle)
        return failure(HttpError::Initialization, CURLE_FAILED_INIT, origin);
    CURLcode code = CURLE_OK;
    const auto set = [&](CURLoption option, auto value) {
        if (code == CURLE_OK)
            code = curl_easy_setopt(handle.get(), option, value);
    };
    set(CURLOPT_CURLU, url.get());
    set(CURLOPT_PROTOCOLS_STR, "http,https");
    set(CURLOPT_REDIR_PROTOCOLS_STR, scheme == "https" ? "https" : "http,https");
    set(CURLOPT_FOLLOWLOCATION, request.follow_redirects ? CURLFOLLOW_OBEYCODE : 0L);
    set(CURLOPT_MAXREDIRS, 5L);
    set(CURLOPT_SSL_VERIFYPEER, 1L);
    set(CURLOPT_SSL_VERIFYHOST, 2L);
    if (!request.use_environment_proxy)
        set(CURLOPT_PROXY, "");
    set(CURLOPT_NOSIGNAL, 1L);
    set(CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(request.connect_timeout_ms));
    set(CURLOPT_TIMEOUT_MS, static_cast<long>(request.total_timeout_ms));
    // HTTPHEADER 中显式的 User-Agent 会覆盖此默认值。
    set(CURLOPT_USERAGENT, (std::string("MaaWeb/") + kWebUiVersion).c_str());
    set(CURLOPT_HTTPHEADER, headers.get());
    if (method == "HEAD")
        set(CURLOPT_NOBODY, 1L);
    if (method == "POST" || custom) {
        set(CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(request.body.size()));
        set(CURLOPT_POSTFIELDS, request.body.c_str());
        if (custom)
            set(CURLOPT_CUSTOMREQUEST, method.c_str());
    }
    set(CURLOPT_WRITEFUNCTION, write_body);
    set(CURLOPT_WRITEDATA, &transfer);
    set(CURLOPT_NOPROGRESS, 0L);
    set(CURLOPT_XFERINFOFUNCTION, check_stop);
    set(CURLOPT_XFERINFODATA, &stop);
    if (code != CURLE_OK)
        return failure(HttpError::Initialization, code, origin);

    const auto start = std::chrono::steady_clock::now();
    code = curl_easy_perform(handle.get());
    const auto elapsed = std::chrono::steady_clock::now() - start;
    auto& response = transfer.response;
    curl_easy_getinfo(handle.get(), CURLINFO_RESPONSE_CODE, &response.status);
    response.headers = response_headers(handle.get());
    response.curl_code = code;
    response.transport_ok = code == CURLE_OK || (code == CURLE_WRITE_ERROR && response.body_truncated);
    if (!response.transport_ok) {
        response.error_kind = classify(code);
        response.error = error_summary(code, origin);
    }
    spdlog::debug("HTTP {} {} status={} curl_code={} elapsed_ms={}", method, origin,
        response.status, response.curl_code, std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
    return std::move(response);
}

} // namespace maaweb::webui::net
