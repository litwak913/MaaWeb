if(MAAWEB_PACKAGE_LINUX)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64"
            OR NOT VCPKG_TARGET_TRIPLET STREQUAL "x64-linux")
        message(FATAL_ERROR "linux-release 需要 Linux x86_64 和 x64-linux triplet")
    endif()
    # 仅在安装时改写入口的搜索路径，构建树中的两个共享库仍在各自的子目录。
    set_target_properties(MaaWeb PROPERTIES INSTALL_RPATH "$ORIGIN")
    set(package_platform "linux-x86_64")
    set(CPACK_GENERATOR "TGZ")
elseif(WIN32 AND VCPKG_TARGET_TRIPLET STREQUAL "x64-windows-static-md")
    # 原版 MAA 会拒绝根目录中的未知 DLL，第三方库静态链接。
    set(package_platform "win-x64")
    set(CPACK_GENERATOR "ZIP")
else()
    return()
endif()

install(TARGETS MaaWeb MaaWebUI MaaWebDesktop RUNTIME DESTINATION . LIBRARY DESTINATION .)

# 包名与 /api/status 共用版本来源，修改头文件时重新生成 CPack 配置。
set(version_header "${PROJECT_SOURCE_DIR}/webui/include/main/version.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${version_header}")
file(STRINGS "${version_header}" version_line REGEX "kWebUiVersion *=")
if(NOT version_line MATCHES "kWebUiVersion *= *\"([0-9]+[.][0-9]+[.][0-9]+)\"")
    message(FATAL_ERROR "无法从 ${version_header} 提取 kWebUiVersion")
endif()

set(CPACK_PACKAGE_VERSION "${CMAKE_MATCH_1}")
set(CPACK_PACKAGE_FILE_NAME "MaaWeb-v${CPACK_PACKAGE_VERSION}-${package_platform}")
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY OFF)
include(CPack)
