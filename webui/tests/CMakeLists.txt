# M2 起承载 MaaCoreAdapter 契约测试；M0 冒烟打通管线，M1 增事件总线与配置用例
add_executable(
    maaweb-tests
    test_smoke.cpp
    test_event_bus.cpp
    test_event_normalizer.cpp
    test_ws_frame_queue.cpp
    test_config.cpp
    test_core_adapter.cpp
    test_recruit_tags.cpp
    test_tasks.cpp
    test_task_executor.cpp
    test_start_coordinator.cpp
    test_shell_target.cpp
    test_token_equal.cpp
    test_http_server.cpp
)
find_package(httplib CONFIG REQUIRED)
target_link_libraries(
    maaweb-tests
    PRIVATE doctest::doctest
            spdlog::spdlog
            nlohmann_json::nlohmann_json
            httplib::httplib
            MaaWebUI
)
add_test(NAME maaweb-tests COMMAND maaweb-tests)
