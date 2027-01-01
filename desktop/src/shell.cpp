#include "desktop/shell.h"

#include "devtools.h"

#include <webview/webview.h>

#include <cctype>
#include <cstdio>
#include <string>
#include <string_view>

namespace maaweb::desktop {
#ifdef MAAWEB_TRAY
webview_error_t run_with_tray(webview_t, const ShellOptions&);
#endif
namespace {

    bool starts_with_ci(std::string_view text, std::string_view prefix)
    {
        if (text.size() < prefix.size())
            return false;
        for (size_t i = 0; i < prefix.size(); ++i) {
            if (std::tolower(static_cast<unsigned char>(text[i])) != std::tolower(static_cast<unsigned char>(prefix[i])))
                return false;
        }
        return true;
    }

    bool valid_port(std::string_view text)
    {
        if (text.empty())
            return false;
        unsigned value = 0;
        for (const char ch : text) {
            if (!std::isdigit(static_cast<unsigned char>(ch)))
                return false;
            value = value * 10 + static_cast<unsigned>(ch - '0');
            if (value > 65535)
                return false;
        }
        return true;
    }

    // 仅接受带 host 的绝对 http(s) URL；拒绝 file/data/相对路径，避免窗口静默白屏。
    bool valid_url(std::string_view url)
    {
        if (url.empty())
            return false;
        for (const char ch : url) {
            const auto byte = static_cast<unsigned char>(ch);
            if (byte < 0x20 || byte == 0x7f || std::isspace(byte))
                return false;
        }

        size_t prefix_len = 0;
        if (starts_with_ci(url, "http://"))
            prefix_len = 7;
        else if (starts_with_ci(url, "https://"))
            prefix_len = 8;
        else
            return false;

        const std::string_view rest = url.substr(prefix_len);
        const size_t authority_end = rest.find_first_of("/?#");
        const std::string_view authority = rest.substr(0, authority_end);
        if (authority.empty())
            return false;

        // 丢弃可选的 userinfo，仅校验 host[:port] 部分。
        std::string_view host_port = authority;
        if (const size_t at = host_port.rfind('@'); at != std::string_view::npos)
            host_port = host_port.substr(at + 1);
        if (host_port.empty())
            return false;

        if (host_port.front() == '[') {
            const size_t close = host_port.find(']');
            if (close == std::string_view::npos || close == 1)
                return false;
            const std::string_view after = host_port.substr(close + 1);
            return after.empty() || (after.front() == ':' && valid_port(after.substr(1)));
        }

        const size_t colon = host_port.find(':');
        const std::string_view host = host_port.substr(0, colon);
        if (host.empty())
            return false;
        if (colon == std::string_view::npos)
            return true;
        return valid_port(host_port.substr(colon + 1));
    }

    const char* webview_error_name(webview_error_t error)
    {
        switch (error) {
        case WEBVIEW_ERROR_OK:
            return "OK";
        case WEBVIEW_ERROR_MISSING_DEPENDENCY:
            return "missing WebView runtime/dependency";
        case WEBVIEW_ERROR_CANCELED:
            return "canceled";
        case WEBVIEW_ERROR_INVALID_STATE:
            return "invalid state";
        case WEBVIEW_ERROR_INVALID_ARGUMENT:
            return "invalid argument";
        case WEBVIEW_ERROR_UNSPECIFIED:
            return "unspecified error";
        case WEBVIEW_ERROR_DUPLICATE:
            return "duplicate";
        case WEBVIEW_ERROR_NOT_FOUND:
            return "not found";
        }
        return "unknown error";
    }

    void report_error(std::string_view message, webview_error_t error)
    {
        std::fprintf(stderr, "MaaWeb desktop: %.*s (%s, code %d)\n",
            static_cast<int>(message.size()), message.data(), webview_error_name(error),
            static_cast<int>(error));
    }

    int fail_and_destroy(webview_t webview, std::string_view message, webview_error_t error)
    {
        report_error(message, error);
        (void)webview_destroy(webview);
        return 1;
    }

} // namespace

int run_shell(const ShellOptions& options)
{
    if (!valid_url(options.url)) {
        std::fputs("MaaWeb desktop: invalid URL (expected absolute http:// or https:// URL with a host)\n", stderr);
        return 1;
    }
    if (options.width <= 0 || options.height <= 0) {
        std::fputs("MaaWeb desktop: window size must be positive\n", stderr);
        return 1;
    }

    const bool devtools = devtools_enabled_from_env();
    webview_t webview = webview_create(devtools ? 1 : 0, nullptr);
    if (webview == nullptr) {
        std::fputs("MaaWeb desktop: failed to create webview window (missing platform WebView runtime?)\n", stderr);
        return 1;
    }

    if (const auto error = webview_set_title(webview, options.title.c_str()); error != WEBVIEW_ERROR_OK)
        return fail_and_destroy(webview, "failed to set window title", error);
    if (const auto error = webview_set_size(webview, options.width, options.height, WEBVIEW_HINT_NONE);
        error != WEBVIEW_ERROR_OK)
        return fail_and_destroy(webview, "failed to set window size", error);
    if (const auto error = webview_navigate(webview, options.url.c_str()); error != WEBVIEW_ERROR_OK)
        return fail_and_destroy(webview, "failed to navigate to daemon URL", error);

#ifdef MAAWEB_TRAY
    const auto run_error = run_with_tray(webview, options);
#else
    const auto run_error = webview_run(webview);
#endif
    const auto destroy_error = webview_destroy(webview);
    if (run_error != WEBVIEW_ERROR_OK) {
        report_error("webview main loop failed", run_error);
        return 1;
    }
    if (destroy_error != WEBVIEW_ERROR_OK) {
        report_error("failed to destroy webview window", destroy_error);
        return 1;
    }
    return 0;
}

} // namespace maaweb::desktop
