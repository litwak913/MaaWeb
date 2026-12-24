# Upstream master pin for M4 (see docs/plan/000-overview.md D22).
# Do not point at a moving branch; bump REF and version-string together.
vcpkg_from_git(
    OUT_SOURCE_PATH SOURCE_PATH
    URL https://github.com/webview/webview.git
    REF f244320ab0d82fdab98a094e02996fc26d0ffd0c
    PATCHES
        windows-webview2-sdk.patch
)

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -DWEBVIEW_BUILD=ON
        -DWEBVIEW_BUILD_TESTS=OFF
        -DWEBVIEW_BUILD_EXAMPLES=OFF
        -DWEBVIEW_BUILD_DOCS=OFF
        -DWEBVIEW_BUILD_AMALGAMATION=OFF
        -DWEBVIEW_ENABLE_CHECKS=OFF
        -DWEBVIEW_ENABLE_PACKAGING=OFF
        -DWEBVIEW_INSTALL_TARGETS=ON
        -DWEBVIEW_INSTALL_DOCS=OFF
        -DWEBVIEW_BUILD_SHARED_LIBRARY=OFF
        -DWEBVIEW_BUILD_STATIC_LIBRARY=ON
)

vcpkg_cmake_install()
vcpkg_cmake_config_fixup(CONFIG_PATH lib/cmake/webview PACKAGE_NAME webview)
vcpkg_copy_pdbs()

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include")
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/share")

vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
