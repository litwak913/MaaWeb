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

if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(SDL3 CONFIG REQUIRED)
    find_package(CMakeRC CONFIG REQUIRED)
    find_package(nlohmann_json CONFIG REQUIRED)
    cmrc_add_resource_library(TrayAssets NAMESPACE tray_assets WHENCE "${PROJECT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/icon.png"
        "${PROJECT_SOURCE_DIR}/front/src/lib/i18n/locales/tray.json")
    set_target_properties(TrayAssets PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_sources(MaaWebDesktop PRIVATE src/tray.cpp)
    target_compile_definitions(MaaWebDesktop PRIVATE MAAWEB_TRAY)
    target_link_libraries(MaaWebDesktop PRIVATE SDL3::SDL3 TrayAssets nlohmann_json::nlohmann_json)
    if(WIN32)
        target_link_libraries(MaaWebDesktop PRIVATE comctl32)
    else()
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET gtk+-3.0)
        target_link_libraries(MaaWebDesktop PRIVATE PkgConfig::GTK3)
    endif()
endif()
