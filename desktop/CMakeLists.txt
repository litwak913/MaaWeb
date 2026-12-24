find_package(webview CONFIG REQUIRED)

add_library(MaaWebDesktop SHARED src/shell.cpp)
target_link_libraries(MaaWebDesktop PRIVATE webview::core_static)
