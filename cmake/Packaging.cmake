# 原版 MAA 会拒绝根目录中的未知 DLL。第三方库静态链接，仅安装三个运行时目标。
install(TARGETS MaaWeb MaaWebUI MaaWebDesktop RUNTIME DESTINATION .)

# 包名与 /api/status 共用版本来源，修改头文件时重新生成 CPack 配置。
set(version_header "${PROJECT_SOURCE_DIR}/webui/include/main/version.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${version_header}")
file(STRINGS "${version_header}" version_line REGEX "kWebUiVersion *=")
if(NOT version_line MATCHES "kWebUiVersion *= *\"([0-9]+[.][0-9]+[.][0-9]+)\"")
    message(FATAL_ERROR "无法从 ${version_header} 提取 kWebUiVersion")
endif()

set(CPACK_PACKAGE_VERSION "${CMAKE_MATCH_1}")
set(CPACK_PACKAGE_FILE_NAME "MaaWeb-v${CPACK_PACKAGE_VERSION}-win-x64")
set(CPACK_GENERATOR "ZIP")
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY OFF)
include(CPack)
