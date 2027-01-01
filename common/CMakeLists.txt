# 进程启动早期也能使用的叶子模块：只依赖系统接口，不链接 webui / spdlog。
add_library(
    MaaWebCrash STATIC
    src/crash_format.cpp
    src/crash_handler.cpp
)
target_include_directories(MaaWebCrash PUBLIC include)
set_target_properties(MaaWebCrash PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
