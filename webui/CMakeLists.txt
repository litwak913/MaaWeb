add_library(
    MaaWebUI SHARED
    src/http/http_server.cpp
    src/main/daemon.cpp
    src/main/logging.cpp
    src/main/signals.cpp
)

# entry / tests 以 "main/xxx.h" 形式消费头文件（include/ 与 src/ 镜像分层）
target_include_directories(MaaWebUI PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_definitions(MaaWebUI PRIVATE MAAWEB_UI_BUILD)
# Q14a：静态目录开发回落定位源码树 front/dist（发布构建中该路径不存在即跳过）
target_compile_definitions(MaaWebUI PRIVATE MAAWEB_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
find_package(spdlog CONFIG REQUIRED)
target_link_libraries(MaaWebUI PRIVATE spdlog::spdlog)

find_package(httplib CONFIG REQUIRED)
target_link_libraries(MaaWebUI PRIVATE httplib::httplib)

find_package(nlohmann_json CONFIG REQUIRED)
target_link_libraries(MaaWebUI PRIVATE nlohmann_json::nlohmann_json)

find_package(doctest CONFIG REQUIRED)
add_subdirectory(tests)
