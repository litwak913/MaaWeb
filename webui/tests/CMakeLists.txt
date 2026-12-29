find_package(doctest CONFIG REQUIRED)

add_executable(
    maaweb-tests
    ${MAAWEB_SHELL_SOURCES}
    test_main.cpp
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
target_compile_definitions(maaweb-tests PRIVATE MAAWEB_UI_STATIC)
target_link_libraries(maaweb-tests PRIVATE MaaWebUIInternal doctest::doctest)
add_test(NAME maaweb-tests COMMAND maaweb-tests --test-suite-exclude=native)
add_test(NAME maaweb-native-tests COMMAND maaweb-tests --native)
set_tests_properties(maaweb-native-tests PROPERTIES SKIP_RETURN_CODE 77)
