find_package(nlohmann_json CONFIG REQUIRED)
find_package(PNG REQUIRED)
find_package(JPEG REQUIRED)
find_package(TIFF REQUIRED)
find_package(LibLZMA REQUIRED)
find_package(ZLIB REQUIRED)
find_path(CD_STB_INCLUDE stb_image.h REQUIRED)
file(GLOB stb_headers "${CD_STB_INCLUDE}/stb_*.h")
file(COPY ${stb_headers} DESTINATION "${CD_DILIGENT_TOOLS}/ThirdParty/stb")
add_library(Diligent-JSON INTERFACE)
target_link_libraries(Diligent-JSON INTERFACE nlohmann_json::nlohmann_json)
get_target_property(json_include nlohmann_json::nlohmann_json INTERFACE_INCLUDE_DIRECTORIES)
target_include_directories(Diligent-JSON INTERFACE "${json_include}/nlohmann")
target_compile_definitions(Diligent-JSON INTERFACE JSON_DIAGNOSTICS=1)
set(DILIGENT_INSTALL_TOOLS OFF CACHE BOOL "Selected static modules only" FORCE)
add_subdirectory("${CD_DILIGENT_TOOLS}/TextureLoader" tools-textures EXCLUDE_FROM_ALL)
add_subdirectory("${CD_DILIGENT_TOOLS}/AssetLoader" tools-assets EXCLUDE_FROM_ALL)
target_include_directories(Diligent-TextureLoader PRIVATE "${PNG_INCLUDE_DIRS}")

include("${CD_DILIGENT_FX}/BuildUtils.cmake")
file(GLOB_RECURSE fx_shaders LIST_DIRECTORIES false "${CD_DILIGENT_FX}/Shaders/*.*")
set(shader_directory "${CMAKE_CURRENT_BINARY_DIR}/pbr-shaders")
file(MAKE_DIRECTORY "${shader_directory}")
convert_shaders_to_headers("${fx_shaders}" "${shader_directory}" "${shader_directory}/shaders_list.h" shader_headers)
add_library(cd_diligent_pbr STATIC
    "${CD_DILIGENT_FX}/PBR/src/PBR_Renderer.cpp"
    "${CD_DILIGENT_FX}/PBR/src/GLTF_PBR_Renderer.cpp"
    "${CD_DILIGENT_FX}/Components/src/ShadowMapManager.cpp"
    "${CD_DILIGENT_FX}/Utilities/src/DiligentFXShaderSourceStreamFactory.cpp"
    ${shader_headers} "${shader_directory}/shaders_list.h")
target_include_directories(cd_diligent_pbr PRIVATE "${CD_DILIGENT_FX}" "${shader_directory}"
    "${CD_DILIGENT_FX}/PBR/interface" "${CD_DILIGENT_FX}/Components/interface")
target_link_libraries(cd_diligent_pbr PRIVATE Diligent-BuildSettings Diligent-GraphicsEngine Diligent-GraphicsTools
    Diligent-AssetLoader Diligent-TextureLoader)
set_common_target_properties(cd_diligent_pbr)
