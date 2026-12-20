add_executable(MaaWeb src/main.cpp)

find_package(CLI11 CONFIG REQUIRED)
target_link_libraries(MaaWeb PRIVATE MaaWebUI MaaWebDesktop CLI11::CLI11)