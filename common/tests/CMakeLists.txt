find_package(doctest CONFIG REQUIRED)

add_executable(
    maaweb-common-tests
    test_main.cpp
    test_crash_format.cpp
    test_crash_handler.cpp
)
target_link_libraries(maaweb-common-tests PRIVATE MaaWebCrash doctest::doctest)
add_test(NAME maaweb-common-tests COMMAND maaweb-common-tests)
