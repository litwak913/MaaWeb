#pragma once

#include <cstddef>
#include <string>

namespace maaweb::webui::http {

// 常数时间比较，防时序侧信道；长度不等直接判不等（避免窄类型截断长度差）
inline bool token_equal(const std::string& given, const std::string& expected)
{
    if (given.size() != expected.size()) {
        return false;
    }
    const auto a = reinterpret_cast<const unsigned char*>(given.data());
    const auto b = reinterpret_cast<const unsigned char*>(expected.data());
    unsigned int diff = 0;
    for (std::size_t i = 0; i < given.size(); ++i) {
        diff |= static_cast<unsigned int>(a[i]) ^ static_cast<unsigned int>(b[i]);
    }
    return diff == 0;
}

} // namespace maaweb::webui::http
