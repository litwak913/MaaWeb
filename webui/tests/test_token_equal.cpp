#include "http/token_equal.h"

#include <doctest/doctest.h>

#include <string>

TEST_CASE("token_equal：精确匹配且长度差为 256 倍数的前缀串判不等")
{
    using maaweb::webui::http::token_equal;

    const std::string expected = "abc-token-123";
    CHECK(token_equal(expected, expected));
    CHECK(token_equal("", ""));
    CHECK_FALSE(token_equal(expected, "abc-token-124")); // 同长异值
    CHECK_FALSE(token_equal("", expected));

    // 回归 C4：原实现用 unsigned char 累计 (given.size() ^ expected.size())，长度差 256 截断为 0
    CHECK_FALSE(token_equal(expected + std::string(256, 'x'), expected));
    CHECK_FALSE(token_equal(expected + std::string(512, 'x'), expected));
    CHECK_FALSE(token_equal(expected, expected + std::string(256, 'x')));
    CHECK_FALSE(token_equal("a", std::string(257, 'a')));
}
