add_executable(MaaWeb src/main.cpp)

target_link_libraries(MaaWeb PRIVATE MaaWebUI MaaWebDesktop)