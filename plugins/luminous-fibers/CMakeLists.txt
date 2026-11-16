include("${CMAKE_CURRENT_LIST_DIR}/../common/SdkTool.cmake")
cd_plugin_sdk_tool(cd_luminous_sdk_tool CD_LUMINOUS_LICENSE)
cd_plugin_canvas_license(tweeny CD_LUMINOUS_TWEENY_LICENSE)
cd_plugin_canvas_license(yoga CD_LUMINOUS_YOGA_LICENSE)

add_library(cd_luminous_core STATIC Model.cpp Renderer.cpp Instance.cpp)
target_include_directories(cd_luminous_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../..")
target_link_libraries(cd_luminous_core PUBLIC CyberDesktopSDK::SDK PRIVATE cd_widget_core)
add_library(cd_luminous_fibers MODULE Plugin.cpp)
target_link_libraries(cd_luminous_fibers PRIVATE cd_luminous_core)
target_compile_definitions(cd_luminous_fibers PRIVATE CD_PLUGIN_BUILD)
set(id com.cyberdesktop.music.luminous-fibers.4x2)
set_target_properties(cd_luminous_fibers PROPERTIES PREFIX "" OUTPUT_NAME plugin
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/${id}"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/${id}")
add_executable(cd_luminous_tests EXCLUDE_FROM_ALL tools/Tests.cpp)
target_link_libraries(cd_luminous_tests PRIVATE cd_luminous_core d3d11)
foreach(target cd_luminous_core cd_luminous_fibers cd_luminous_tests)
    target_compile_options(${target} PRIVATE /utf-8 /W4)
    set_target_properties(${target} PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF
        DISABLE_PRECOMPILE_HEADERS ON UNITY_BUILD OFF MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endforeach()
set(source "${CMAKE_CURRENT_SOURCE_DIR}/packages/4x2")
cd_asset_target(cd_luminous_package ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:cd_luminous_fibers>/licenses"
    COMMAND $<TARGET_FILE:cd_luminous_sdk_tool> descriptor "${source}/plugin.textproto" "$<TARGET_FILE_DIR:cd_luminous_fibers>/descriptor.pb"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${source}/plugin.textproto" "$<TARGET_FILE_DIR:cd_luminous_fibers>/plugin.textproto"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${source}/preview.png" "$<TARGET_FILE_DIR:cd_luminous_fibers>/preview.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${source}/preview-light.png" "$<TARGET_FILE_DIR:cd_luminous_fibers>/preview-light.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${source}/preview-dark.png" "$<TARGET_FILE_DIR:cd_luminous_fibers>/preview-dark.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${source}/preview-color.png" "$<TARGET_FILE_DIR:cd_luminous_fibers>/preview-color.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/README.txt" "$<TARGET_FILE_DIR:cd_luminous_fibers>/README.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CD_LUMINOUS_LICENSE}" "$<TARGET_FILE_DIR:cd_luminous_fibers>/licenses/CyberDesktopSDK-MIT.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CD_LUMINOUS_TWEENY_LICENSE}" "$<TARGET_FILE_DIR:cd_luminous_fibers>/licenses/Tweeny-MIT.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CD_LUMINOUS_YOGA_LICENSE}" "$<TARGET_FILE_DIR:cd_luminous_fibers>/licenses/Yoga-MIT.txt"
    DEPENDS cd_luminous_fibers cd_luminous_sdk_tool "${source}/plugin.textproto" "${source}/preview.png"
        "${source}/preview-light.png" "${source}/preview-dark.png" "${source}/preview-color.png"
        "${CMAKE_CURRENT_SOURCE_DIR}/README.txt" VERBATIM)
add_custom_target(cd_luminous_packages DEPENDS cd_luminous_package)
