include("${CMAKE_CURRENT_LIST_DIR}/../common/SdkTool.cmake")
cd_plugin_sdk_tool(cd_neon_sdk_tool CD_NEON_LICENSE)
add_library(cd_neon_core STATIC Model.cpp Renderer.cpp Instance.cpp)
target_include_directories(cd_neon_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../..")
target_link_libraries(cd_neon_core PUBLIC CyberDesktopSDK::SDK PRIVATE cd_beat_audio dxguid)
add_library(cd_neon_orbit MODULE Plugin.cpp)
target_link_libraries(cd_neon_orbit PRIVATE cd_neon_core)
target_compile_definitions(cd_neon_orbit PRIVATE CD_PLUGIN_BUILD)
set(id com.cyberdesktop.music.neon-orbit.4x2)
set_target_properties(cd_neon_orbit PROPERTIES PREFIX "" OUTPUT_NAME plugin
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/${id}"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/${id}")
add_executable(cd_neon_tests EXCLUDE_FROM_ALL tools/Tests.cpp)
target_link_libraries(cd_neon_tests PRIVATE cd_neon_core cd_beat_machine_testhost_test_support d3d11)
foreach(target cd_neon_core cd_neon_orbit cd_neon_tests)
    target_compile_options(${target} PRIVATE /utf-8 /W4)
    set_target_properties(${target} PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF
        DISABLE_PRECOMPILE_HEADERS ON UNITY_BUILD OFF
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endforeach()
cd_asset_target(cd_neon_package ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:cd_neon_orbit>/licenses"
    COMMAND $<TARGET_FILE:cd_neon_sdk_tool> descriptor "${CMAKE_CURRENT_SOURCE_DIR}/plugin.textproto" "$<TARGET_FILE_DIR:cd_neon_orbit>/descriptor.pb"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/plugin.textproto" "$<TARGET_FILE_DIR:cd_neon_orbit>/plugin.textproto"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/preview.png" "$<TARGET_FILE_DIR:cd_neon_orbit>/preview.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/README.txt" "$<TARGET_FILE_DIR:cd_neon_orbit>/README.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CD_NEON_LICENSE}" "$<TARGET_FILE_DIR:cd_neon_orbit>/licenses/CyberDesktopSDK-MIT.txt"
    DEPENDS cd_neon_orbit cd_neon_sdk_tool "${CMAKE_CURRENT_SOURCE_DIR}/plugin.textproto"
        "${CMAKE_CURRENT_SOURCE_DIR}/preview.png" "${CMAKE_CURRENT_SOURCE_DIR}/README.txt" VERBATIM)
