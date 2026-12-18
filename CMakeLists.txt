cmake_minimum_required(VERSION 3.24)
project(MaaWeb)

set(CMAKE_CXX_STANDARD 20)

enable_testing()

add_subdirectory(webui)
add_subdirectory(desktop)
add_subdirectory(entry)
