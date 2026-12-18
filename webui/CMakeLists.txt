add_library(MaaWebUI SHARED src/main/daemon.cpp)

find_package(doctest CONFIG REQUIRED)
add_subdirectory(tests)
