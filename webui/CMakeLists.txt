# 发布构建形态（D19）：front/dist 经 CMakeRC 编入本库，发布物无需旁置静态目录。
# 默认关闭——开发流沿用目录搜索链（Q3b/Q14a）。
option(MAAWEB_EMBED_FRONT "将 front/dist 嵌入 MaaWebUI（发布构建形态）" OFF)

add_library(
    MaaWebUI SHARED
    src/app/daemon_app.cpp
    src/app/daemon_boot.cpp
    src/bus/event_bus.cpp
    src/bus/event_normalizer.cpp
    src/config/config_store.cpp
    src/core/core_native.cpp
    src/core/core_paths.cpp
    src/core/core_stub.cpp
    src/http/embedded_front.cpp
    src/http/http_api_config.cpp
    src/http/http_api_control.cpp
    src/http/http_api_resources.cpp
    src/http/http_api_tasks.cpp
    src/http/http_reply.cpp
    src/http/http_server.cpp
    src/http/mime_types.cpp
    src/http/ws_frame_queue.cpp
    src/main/daemon.cpp
    src/main/heartbeat.cpp
    src/main/logging.cpp
    src/main/paths.cpp
    src/main/shell_target.cpp
    src/main/signals.cpp
    src/resources/recruit_tag_catalog.cpp
    src/tasks/connect_request.cpp
    src/tasks/queue_control.cpp
    src/tasks/start_coordinator.cpp
    src/tasks/task_executor.cpp
    src/tasks/task_queue.cpp
    src/tasks/task_registry.cpp
    src/tasks/task_run_tracker.cpp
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

# 事件总线队列（001 事件流预记录：moodycamel，回调侧零阻塞；pimpl 私有链接）
find_package(concurrentqueue CONFIG REQUIRED)
target_link_libraries(MaaWebUI PRIVATE concurrentqueue::concurrentqueue)

# Native core 运行时装载（dlopen / LoadLibrary，D9：构建期零链接 core）
target_link_libraries(MaaWebUI PRIVATE ${CMAKE_DL_LIBS})

find_package(doctest CONFIG REQUIRED)
add_subdirectory(tests)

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
    # OBJECT 库随本 SHARED 库链接（CMake 自动为链接入共享库的对象库启用 PIC），
    # PRIVATE：资源符号不外泄，MAAWEB_FRONT_EMBEDDED 守卫源码双态编译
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
    target_link_libraries(MaaWebUI PRIVATE front_resources)
    target_compile_definitions(MaaWebUI PRIVATE MAAWEB_FRONT_EMBEDDED)
endif()
