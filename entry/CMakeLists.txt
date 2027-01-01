add_executable(MaaWeb src/main.cpp src/daemon_process.cpp)

find_package(CLI11 CONFIG REQUIRED)
target_link_libraries(MaaWeb PRIVATE MaaWebCrash MaaWebUI MaaWebDesktop CLI11::CLI11)
