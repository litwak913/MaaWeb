option(MAAWEB_EMBED_FRONT "将 front/dist 嵌入 MaaWebUI（发布构建形态）" OFF)

find_package(spdlog CONFIG REQUIRED)
find_package(httplib CONFIG REQUIRED)
find_package(CURL CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(concurrentqueue CONFIG REQUIRED)

# 共享库和测试复用同一份实现，内部类型无需跨 DLL 边界。
add_library(
    MaaWebUIInternal STATIC
    src/app/daemon_app.cpp
    src/app/daemon_boot.cpp
    src/bus/event_bus.cpp
    src/bus/event_normalizer.cpp
    src/config/config_store.cpp
    src/copilot/copilot_store.cpp
    src/core/core_native.cpp
    src/core/core_paths.cpp
    src/core/core_stub.cpp
    src/core/load_diagnostics.cpp
    src/recognition/recognition_store.cpp
    src/http/debug_auth_bypass.cpp
    src/http/embedded_front.cpp
    src/http/http_api_config.cpp
    src/http/http_api_control.cpp
    src/http/http_api_copilot.cpp
    src/http/http_api_resources.cpp
    src/http/http_api_tasks.cpp
    src/http/http_reply.cpp
    src/http/http_server.cpp
    src/http/mime_types.cpp
    src/http/ws_frame_queue.cpp
    src/main/heartbeat.cpp
    src/main/logging.cpp
    src/main/signals.cpp
    src/net/http_client.cpp
    src/net/http_queue.cpp
    src/resources/activity_source.cpp
    src/resources/infrast_plan_store.cpp
    src/resources/operator_catalog.cpp
    src/resources/item_catalog.cpp
    src/resources/recruit_tag_catalog.cpp
    src/resources/stage_catalog.cpp
    src/schedule/game_calendar.cpp
    src/schedule/preview.cpp
    src/schedule/records.cpp
    src/tasks/connect_request.cpp
    src/tasks/entry_decision.cpp
    src/tasks/fight.cpp
    src/tasks/infrast.cpp
    src/tasks/queue_control.cpp
    src/tasks/record_gates.cpp
    src/tasks/record_writer.cpp
    src/tasks/report_handler.cpp
    src/tasks/start_coordinator.cpp
    src/tasks/task_executor.cpp
    src/tasks/task_queue.cpp
    src/tasks/task_registry.cpp
    src/tasks/task_run_tracker.cpp
    src/util/file_io.cpp
)

set_target_properties(MaaWebUIInternal PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(MaaWebUIInternal PUBLIC include)
target_compile_definitions(MaaWebUIInternal PRIVATE MAAWEB_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(MaaWebUIInternal
    PUBLIC MaaWebCrash spdlog::spdlog httplib::httplib nlohmann_json::nlohmann_json
    PRIVATE concurrentqueue::concurrentqueue CURL::libcurl ${CMAKE_DL_LIBS}
)

# 壳探测入口也有单测，分别按 DLL 导出和普通函数编译。
set(MAAWEB_SHELL_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/main/paths.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/main/shell_target.cpp
)
add_library(MaaWebUI SHARED src/main/daemon.cpp ${MAAWEB_SHELL_SOURCES})
target_link_libraries(MaaWebUI PRIVATE MaaWebUIInternal)
target_include_directories(MaaWebUI INTERFACE include)
target_compile_definitions(MaaWebUI PRIVATE MAAWEB_UI_BUILD)
set_target_properties(MaaWebUI MaaWebUIInternal PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)
# 编译器的可见性设置不影响已编译的第三方静态库。
if(APPLE)
    # Mach-O 按修饰名筛选，通配参数类型；匹配整个命名空间会对隐藏符号逐个报警。
    foreach(api IN ITEMS run_daemon executable_path resolve_shell_target probe_daemon request_daemon_shutdown)
        string(LENGTH "${api}" len)
        target_link_options(MaaWebUI PRIVATE "LINKER:-exported_symbol,__ZN6maaweb5webui${len}${api}*")
    endforeach()
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(exports "${CMAKE_CURRENT_SOURCE_DIR}/exports.map")
    target_link_options(MaaWebUI PRIVATE "LINKER:--version-script=${exports}")
    set_property(TARGET MaaWebUI APPEND PROPERTY LINK_DEPENDS "${exports}")
endif()

if(MAAWEB_EMBED_FRONT)
    # CMakeRC 走 vcpkg（D13：cmakerc port 与 vendor 同源的 2.0.0 脚本）
    find_package(CMakeRC CONFIG REQUIRED)
    set(MAAWEB_FRONT_DIST "${CMAKE_SOURCE_DIR}/front/dist")
    if(NOT EXISTS "${MAAWEB_FRONT_DIST}/index.html")
        message(FATAL_ERROR
            "MAAWEB_EMBED_FRONT=ON 但 ${MAAWEB_FRONT_DIST} 缺失或无 index.html："
            "先在 front/ 执行 pnpm build")
    endif()
    # Vite 产物文件名带内容 hash，前端重建后 CONFIGURE_DEPENDS 触发 cmake 重扫
    file(GLOB_RECURSE MAAWEB_FRONT_FILES CONFIGURE_DEPENDS LIST_DIRECTORIES false
        "${MAAWEB_FRONT_DIST}/*")
    cmrc_add_resource_library(
        front_resources
        TYPE OBJECT
        ALIAS maaweb::front_resources
        NAMESPACE maaweb_front
        WHENCE "${MAAWEB_FRONT_DIST}"
        ${MAAWEB_FRONT_FILES}
    )
    # 编入共享库的对象必须 PIC——CMake 不随消费方自动传播，需显式开启
    set_target_properties(front_resources PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_link_libraries(MaaWebUIInternal PRIVATE front_resources)
    target_compile_definitions(MaaWebUIInternal PRIVATE MAAWEB_FRONT_EMBEDDED)
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

if(MAAWEB_BUILD_DOCS)
    set(DOXYGEN_PROJECT_NAME "MaaWeb WebUI")
    set(DOXYGEN_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/docs")
    list(APPEND DOXYGEN_EXCLUDE_PATTERNS "*/include/core/asst/*")
    doxygen_add_docs(
        webui-docs
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        COMMENT "Generating Doxygen documentation for MaaWebUI"
    )
endif()
