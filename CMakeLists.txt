cmake_minimum_required(VERSION 3.24)

# vcpkg 在 project() 加载工具链时就会解析 manifest。
option(BUILD_TESTING "构建测试" ON)
if(BUILD_TESTING)
    list(APPEND VCPKG_MANIFEST_FEATURES tests)
endif()

project(MaaWeb)

set(CMAKE_CXX_STANDARD 20)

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

if(MAAWEB_BUILD_DOCS)
    add_custom_target(docs DEPENDS webui-docs desktop-docs)
endif()
