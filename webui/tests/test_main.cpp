#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include "test_util.h"

#include <cstdio>
#include <string_view>

int main(int argc, char** argv)
{
    doctest::Context context(argc, argv);
    const bool native_only = argc > 1 && std::string_view(argv[1]) == "--native";
    if (!maaweb::test::native_core_dir()) {
        if (native_only) {
            std::puts("MAAWEB_TEST_CORE_DIR 未设置，跳过 Native 契约与真实公招资源测试");
            return 77; // CTest SKIP_RETURN_CODE
        }
        context.addFilter("test-suite-exclude", "native");
    } else if (native_only) {
        context.addFilter("test-suite", "native");
    }
    return context.run();
}
