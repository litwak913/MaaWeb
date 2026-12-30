find_package(webview CONFIG REQUIRED)

add_library(
    MaaWebDesktop SHARED
    src/devtools.cpp
    src/shell.cpp
)

target_include_directories(MaaWebDesktop PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_definitions(MaaWebDesktop PRIVATE MAAWEB_DESKTOP_BUILD)
target_link_libraries(MaaWebDesktop PRIVATE webview::core_static)

if(MAAWEB_BUILD_DOCS)
    set(DOXYGEN_PROJECT_NAME "MaaWeb Desktop")
    set(DOXYGEN_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/docs")
    doxygen_add_docs(
        desktop-docs
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        COMMENT "Generating Doxygen documentation for MaaWebDesktop"
    )
endif()
