cmake_minimum_required(VERSION 3.26)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(CyberDesktopScene3D LANGUAGES CXX)
    find_package(CyberDesktopSDK 1 CONFIG REQUIRED)
endif()
find_package(nlohmann_json CONFIG REQUIRED)
include("${CMAKE_CURRENT_LIST_DIR}/../common/SdkTool.cmake")
cd_plugin_sdk_tool(cd_scene3d_sdk_tool CD_SCENE3D_SDK_LICENSE)
cd_plugin_json_license(CD_SCENE3D_JSON_LICENSE)
add_library(cd_scene3d_plugin MODULE Plugin.cpp Instance.cpp)
target_link_libraries(cd_scene3d_plugin PRIVATE CyberDesktopSDK::SDK nlohmann_json::nlohmann_json)
target_include_directories(cd_scene3d_plugin PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../..")
target_compile_definitions(cd_scene3d_plugin PRIVATE CD_PLUGIN_BUILD NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
target_compile_features(cd_scene3d_plugin PRIVATE cxx_std_20)
target_compile_options(cd_scene3d_plugin PRIVATE /utf-8 /W4)
set_target_properties(cd_scene3d_plugin PROPERTIES PREFIX "" OUTPUT_NAME plugin
    MSVC_RUNTIME_LIBRARY MultiThreaded AUTOMOC OFF AUTOUIC OFF AUTORCC OFF
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/com.cyberdesktop.scene3d.orbit"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/com.cyberdesktop.scene3d.orbit")
set(input "${CMAKE_CURRENT_BINARY_DIR}/package-input")
cd_asset_target(cd_scene3d_plugin_package ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${input}/licenses" "${CMAKE_BINARY_DIR}/scene3d-packages"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:cd_scene3d_plugin>" "${input}/plugin.dll"
    COMMAND $<TARGET_FILE:cd_scene3d_sdk_tool> descriptor "${CMAKE_CURRENT_SOURCE_DIR}/plugin.textproto" "${input}/descriptor.pb"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/README.txt" "${input}/README.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CD_SCENE3D_SDK_LICENSE}" "${input}/licenses/SDK-MIT.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CD_SCENE3D_JSON_LICENSE}" "${input}/licenses/Nlohmann-JSON-MIT.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/preview.png" "${input}/preview.png"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${input}" "$<TARGET_FILE_DIR:cd_scene3d_plugin>"
    COMMAND $<TARGET_FILE:cd_scene3d_sdk_tool> pack "${input}" "${CMAKE_BINARY_DIR}/scene3d-packages/com.cyberdesktop.scene3d.orbit.cdpkg"
    DEPENDS cd_scene3d_plugin cd_scene3d_sdk_tool "${CD_SCENE3D_JSON_LICENSE}" "${CMAKE_CURRENT_SOURCE_DIR}/plugin.textproto"
        "${CMAKE_CURRENT_SOURCE_DIR}/preview.png" "${CMAKE_CURRENT_SOURCE_DIR}/README.txt" VERBATIM)
