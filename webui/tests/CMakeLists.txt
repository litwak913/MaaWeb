# M2 起承载 MaaCoreAdapter 契约测试；M0 先以冒烟用例打通 doctest 管线
add_executable(maaweb-tests test_smoke.cpp)
target_link_libraries(maaweb-tests PRIVATE doctest::doctest)
add_test(NAME maaweb-tests COMMAND maaweb-tests)
