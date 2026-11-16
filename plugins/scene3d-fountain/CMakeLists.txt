cmake_minimum_required(VERSION 3.26)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(CyberDesktopFountain3D LANGUAGES CXX)
    find_package(CyberDesktopSDK 1 CONFIG REQUIRED)
endif()
find_package(nlohmann_json CONFIG REQUIRED)
include("${CMAKE_CURRENT_LIST_DIR}/../common/SdkTool.cmake")
cd_plugin_sdk_tool(cd_fountain3d_sdk_tool CD_FOUNTAIN3D_SDK_LICENSE)
cd_plugin_json_license(CD_FOUNTAIN3D_JSON_LICENSE)
add_library(cd_fountain3d_plugin MODULE Plugin.cpp Instance.cpp)
target_link_libraries(cd_fountain3d_plugin PRIVATE CyberDesktopSDK::SDK nlohmann_json::nlohmann_json)
target_include_directories(cd_fountain3d_plugin PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../..")
target_compile_definitions(cd_fountain3d_plugin PRIVATE CD_PLUGIN_BUILD NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
target_compile_features(cd_fountain3d_plugin PRIVATE cxx_std_20)
target_compile_options(cd_fountain3d_plugin PRIVATE /utf-8 /W4)
set_target_properties(cd_fountain3d_plugin PROPERTIES PREFIX "" OUTPUT_NAME plugin
    MSVC_RUNTIME_LIBRARY MultiThreaded AUTOMOC OFF AUTOUIC OFF AUTORCC OFF
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/com.cyberdesktop.scene3d.fountain"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/com.cyberdesktop.scene3d.fountain")
set(input "${CMAKE_CURRENT_BINARY_DIR}/package-input")
if(TARGET cd_sdk_tool_support)
    add_executable(cd_fountain3d_interaction_tests EXCLUDE_FROM_ALL tools/InteractionTest.cpp)
    target_link_libraries(cd_fountain3d_interaction_tests PRIVATE cd_sdk_tool_support)
    target_include_directories(cd_fountain3d_interaction_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../sdk")
    target_compile_features(cd_fountain3d_interaction_tests PRIVATE cxx_std_20)
    target_compile_options(cd_fountain3d_interaction_tests PRIVATE /utf-8 /W4)
    set_target_properties(cd_fountain3d_interaction_tests PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF
        MSVC_RUNTIME_LIBRARY MultiThreaded RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
    add_dependencies(cd_fountain3d_interaction_tests cd_fountain3d_plugin)
endif()
cd_asset_target(cd_fountain3d_plugin_package ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${input}/licenses"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:cd_fountain3d_plugin>" "${input}/plugin.dll"
    COMMAND $<TARGET_FILE:cd_fountain3d_sdk_tool> descriptor "${CMAKE_CURRENT_SOURCE_DIR}/plugin.textproto" "${input}/descriptor.pb"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/plugin.textproto" "${input}/plugin.textproto"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/README.txt" "${input}/README.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/preview.png" "${input}/preview.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/preview-dark.png" "${input}/preview-dark.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/preview-light.png" "${input}/preview-light.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/preview-color.png" "${input}/preview-color.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CD_FOUNTAIN3D_SDK_LICENSE}" "${input}/licenses/SDK-MIT.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CD_FOUNTAIN3D_JSON_LICENSE}" "${input}/licenses/Nlohmann-JSON-MIT.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${input}" "$<TARGET_FILE_DIR:cd_fountain3d_plugin>"
    DEPENDS cd_fountain3d_plugin cd_fountain3d_sdk_tool "${CMAKE_CURRENT_SOURCE_DIR}/plugin.textproto"
        "${CMAKE_CURRENT_SOURCE_DIR}/README.txt" "${CMAKE_CURRENT_SOURCE_DIR}/preview.png"
        "${CMAKE_CURRENT_SOURCE_DIR}/preview-dark.png" "${CMAKE_CURRENT_SOURCE_DIR}/preview-light.png"
        "${CMAKE_CURRENT_SOURCE_DIR}/preview-color.png" VERBATIM)
