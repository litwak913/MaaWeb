# M2 起承载 MaaCoreAdapter 契约测试；M0 冒烟打通管线，M1 增事件总线与配置用例
add_executable(
    maaweb-tests
    test_smoke.cpp
    test_event_bus.cpp
    test_event_normalizer.cpp
    test_ws_frame_queue.cpp
    test_config.cpp
    test_core_adapter.cpp
    test_tasks.cpp
    test_task_executor.cpp
    test_start_coordinator.cpp
)
target_link_libraries(
    maaweb-tests
    PRIVATE doctest::doctest
            spdlog::spdlog
            nlohmann_json::nlohmann_json
            MaaWebUI
)
add_test(NAME maaweb-tests COMMAND maaweb-tests)
