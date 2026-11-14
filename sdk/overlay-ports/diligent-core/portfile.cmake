vcpkg_check_linkage(ONLY_STATIC_LIBRARY ONLY_STATIC_CRT)
# v2.5.6: b036337d68be2353c9950a85929acf796b9a6d50; archive content pinned below.
vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO DiligentGraphics/DiligentCore
    REF "v${VERSION}"
    SHA512 377242db5e3e92f3cffb592d2fd549c2505cc24bc1953e4ce343a129502906eb3f1414bcae716aa3c7e990e58a847f569f420ad49349c6d1d1d8aff3e83a0839
)
set(scene_options)
if("scene" IN_LIST FEATURES)
    vcpkg_from_github(OUT_SOURCE_PATH TOOLS_SOURCE REPO DiligentGraphics/DiligentTools
        REF 809313db98843b6fbff2f67299282672979a8532
        SHA512 e320d2ad669ede3518c5a6825a9cdc060a0b21f3f9f147032df637ce6102d70270b76121ee7861facbb6fd2c2e7a61bf36fc9a2bcca9bfba4617e2ef02d0ce38)
    vcpkg_from_github(OUT_SOURCE_PATH FX_SOURCE REPO DiligentGraphics/DiligentFX
        REF cb380ac52100672b5762f595acfb6609e0ecc248
        SHA512 d76c04926313394e3e2c637c67fb4a44aa4ea1bd2c7632e11c2882567186da681530102d4b85265bc14b1bac7cbd853549e22186d0649310d2daa4ab22597f1a)
    list(APPEND scene_options "-DCD_DILIGENT_TOOLS=${TOOLS_SOURCE}" "-DCD_DILIGENT_FX=${FX_SOURCE}")
endif()
vcpkg_cmake_configure(
    SOURCE_PATH "${CURRENT_PORT_DIR}"
    OPTIONS "-DCD_DILIGENT_SOURCE=${SOURCE_PATH}" ${scene_options}
)
vcpkg_cmake_install()
vcpkg_cmake_config_fixup(PACKAGE_NAME DiligentCore CONFIG_PATH share/DiligentCore)
vcpkg_install_copyright(FILE_LIST
    "${SOURCE_PATH}/License.txt"
    "${SOURCE_PATH}/ThirdParty/stb/stb_image_write_license.txt"
    "${SOURCE_PATH}/ThirdParty/DirectXShaderCompiler/LICENSE.TXT"
    "${SOURCE_PATH}/ThirdParty/DirectXShaderCompiler/ThirdPartyNotices.txt"
)
if("scene" IN_LIST FEATURES)
    file(INSTALL "${TOOLS_SOURCE}/License.txt" DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}" RENAME Tools.LICENSE)
    file(INSTALL "${TOOLS_SOURCE}/ThirdParty/tinygltf/LICENSE" DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}" RENAME tinygltf.LICENSE)
    file(INSTALL "${FX_SOURCE}/License.txt" DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}" RENAME FX.LICENSE)
endif()
