add_library(
    MaaWebUI SHARED
    src/main/daemon.cpp
    src/main/logging.cpp
    src/main/signals.cpp
)

# entry / tests 以 "main/xxx.h" 形式消费头文件（include/ 与 src/ 镜像分层）
target_include_directories(MaaWebUI PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_definitions(MaaWebUI PRIVATE MAAWEB_UI_BUILD)
find_package(spdlog CONFIG REQUIRED)
target_link_libraries(MaaWebUI PRIVATE spdlog::spdlog)

find_package(doctest CONFIG REQUIRED)
add_subdirectory(tests)
