cmake_minimum_required(VERSION 3.24)

# vcpkg 在 project() 加载工具链时就会解析 manifest。
option(BUILD_TESTING "构建测试" ON)
if(BUILD_TESTING)
    list(APPEND VCPKG_MANIFEST_FEATURES tests)
endif()

project(MaaWeb)

set(CMAKE_CXX_STANDARD 20)

if(MSVC)
    # 源码为无 BOM UTF-8；部分目标不链接 spdlog/fmt，不能依赖其传递 /utf-8
    add_compile_options(/utf-8)
    # 避免 windows.h 的 min/max 宏破坏 std::min/std::max
    add_compile_definitions(NOMINMAX)
endif()

option(MAAWEB_BUILD_DOCS "生成 Doxygen API 文档目标" OFF)

include(CTest)

if(MAAWEB_BUILD_DOCS)
    find_package(Doxygen REQUIRED)

    # 现阶段头文件尚未补齐 Doxygen 注释，先保证符号完整提取且不刷未注释警告。
    set(DOXYGEN_EXTRACT_ALL YES)
    set(DOXYGEN_WARN_IF_UNDOCUMENTED NO)
    set(DOXYGEN_GENERATE_LATEX NO)
endif()

add_subdirectory(webui)
add_subdirectory(desktop)
add_subdirectory(entry)

if(WIN32 AND MAAWEB_EMBED_FRONT AND CMAKE_BUILD_TYPE STREQUAL "Release"
        AND VCPKG_TARGET_TRIPLET STREQUAL "x64-windows-static-md")
    include(cmake/Packaging.cmake)
endif()

if(MAAWEB_BUILD_DOCS)
    add_custom_target(docs DEPENDS webui-docs desktop-docs)
endif()
