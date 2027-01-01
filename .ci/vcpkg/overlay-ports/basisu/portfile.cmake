# Only the basisu tool is used (as a host dependency), so this doesn't install the library
set(VCPKG_POLICY_EMPTY_PACKAGE enabled)
set(VCPKG_BUILD_TYPE release)

# This should match the 3rdparty/basis_universal submodule
vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO BinomialLLC/basis_universal
    REF 4e50eb0203d1f3b9155b1da4a7c2758c43092805
    SHA512 561fa1a6f24499af2fe7ee8fb76ae4ffd9f2884a590ee72665299ac891ad9f39ffd94f8db7294274c7e71280f43e881759cadceac480fcf178f2ba9169f3c2ba
    HEAD_REF master
)

# Uses the bundled zstd, because the encoded files also depend on the zstd version
vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -DBASISU_EXAMPLES=OFF
        "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY=${CURRENT_BUILDTREES_DIR}/${TARGET_TRIPLET}-tools"
)
vcpkg_cmake_build(TARGET basisu)
vcpkg_copy_tools(TOOL_NAMES basisu SEARCH_DIR "${CURRENT_BUILDTREES_DIR}/${TARGET_TRIPLET}-tools" AUTO_CLEAN)

vcpkg_install_copyright(COMMENT [[
basis_universal is provided under Apache-2.0 license terms.
But it includes third-party components with different licenses.]]
    FILE_LIST
        "${SOURCE_PATH}/.reuse/dep5"
        "${SOURCE_PATH}/LICENSE"
        "${SOURCE_PATH}/LICENSES/BSD-2-Clause.txt"
        "${SOURCE_PATH}/LICENSES/BSD-3-Clause.txt"
        "${SOURCE_PATH}/LICENSES/MIT.txt"
)
