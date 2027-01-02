find_package(doctest CONFIG REQUIRED)

# 只供 CoreNative 并发测试动态装载，不链接到测试程序或 daemon。
add_library(maaweb-slow-core MODULE slow_core.cpp)
target_include_directories(maaweb-slow-core PRIVATE ../include)

add_executable(
    maaweb-tests
    ${MAAWEB_SHELL_SOURCES}
    test_main.cpp
    test_event_bus.cpp
    test_event_normalizer.cpp
    test_ws_frame_queue.cpp
    test_config.cpp
    test_file_io.cpp
    test_path_encoding.cpp
    test_core_adapter.cpp
    test_operator_catalog.cpp
    test_item_catalog.cpp
    test_game_calendar.cpp
    test_records.cpp
    test_record_writer.cpp
    test_stage_catalog.cpp
    test_activity_source.cpp
    test_infrast_plans.cpp
    test_copilot.cpp
    test_depot.cpp
    test_recruit_tags.cpp
    test_tasks.cpp
    test_entry_decision.cpp
    test_task_executor.cpp
    test_start_coordinator.cpp
    test_shell_target.cpp
    test_token_equal.cpp
    test_http_client.cpp
    test_http_queue.cpp
    test_report_handler.cpp
    test_debug_auth_bypass.cpp
    test_http_server.cpp
)
target_compile_definitions(maaweb-tests PRIVATE MAAWEB_UI_STATIC)
add_dependencies(maaweb-tests maaweb-slow-core)
set_source_files_properties(test_core_adapter.cpp PROPERTIES
    COMPILE_DEFINITIONS "MAAWEB_SLOW_CORE_PATH=\"$<TARGET_FILE:maaweb-slow-core>\"")
target_link_libraries(maaweb-tests PRIVATE MaaWebUIInternal doctest::doctest)
add_test(NAME maaweb-tests COMMAND maaweb-tests --test-suite-exclude=native)
add_test(NAME maaweb-native-tests COMMAND maaweb-tests --native)
set_tests_properties(maaweb-native-tests PROPERTIES SKIP_RETURN_CODE 77)

# Compile the shell worker against the same loopback client, without loading a GUI.
set_source_files_properties(test_shell_target.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${PROJECT_SOURCE_DIR}/entry/src;${PROJECT_SOURCE_DIR}/desktop/include")
