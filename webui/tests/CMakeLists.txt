# M2 起承载 MaaCoreAdapter 契约测试；M0 冒烟打通管线，M1 增事件总线用例
add_executable(
    maaweb-tests
    test_smoke.cpp
    test_event_bus.cpp
)
target_link_libraries(maaweb-tests PRIVATE doctest::doctest spdlog::spdlog MaaWebUI)
add_test(NAME maaweb-tests COMMAND maaweb-tests)
