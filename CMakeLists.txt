cmake_minimum_required(VERSION 3.24)

# vcpkg 在 project() 加载工具链时就会解析 manifest。
option(BUILD_TESTING "构建测试" ON)
if(BUILD_TESTING)
    list(APPEND VCPKG_MANIFEST_FEATURES tests)
endif()

project(MaaWeb)

set(CMAKE_CXX_STANDARD 20)

include(CTest)

add_subdirectory(webui)
add_subdirectory(desktop)
add_subdirectory(entry)
