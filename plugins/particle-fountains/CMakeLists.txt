include("${CMAKE_CURRENT_LIST_DIR}/../common/SdkTool.cmake")
cd_plugin_sdk_tool(cd_fountains_sdk_tool CD_FOUNTAINS_LICENSE)
cd_plugin_canvas_license(box2d CD_FOUNTAINS_BOX_LICENSE)

include("${CMAKE_CURRENT_LIST_DIR}/../../runtime/scene3d/FountainChoreography.cmake")
add_library(cd_fountains_core STATIC Model.cpp Worker.cpp Renderer.cpp Instance.cpp)
target_link_libraries(cd_fountains_core PUBLIC CyberDesktopSDK::SDK PRIVATE CyberCanvas::Physics2D cd_beat_audio cd_fountain_choreography)
target_include_directories(cd_fountains_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../..")
target_compile_options(cd_fountains_core PRIVATE /utf-8 /W4)
set_target_properties(cd_fountains_core PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" DISABLE_PRECOMPILE_HEADERS ON UNITY_BUILD OFF)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/catalog.json" catalog)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/catalog.json")
string(JSON length LENGTH "${catalog}")
math(EXPR last "${length} - 1")
set(packages)
foreach(index RANGE 0 ${last})
    foreach(key folder id)
        string(JSON ${key} GET "${catalog}" ${index} ${key})
    endforeach()
    string(REPLACE "-" "_" target "cd_fountains_${folder}")
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/packages/${folder}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}/plugin.textproto")
    file(STRINGS "${source}/plugin.textproto" version_line REGEX "^version: " LIMIT_COUNT 1)
    string(REGEX MATCH "\"([^\"]+)\"" version_match "${version_line}")
    set(version "${CMAKE_MATCH_1}")
    if(NOT version)
        message(FATAL_ERROR "Missing fountain package version: ${source}/plugin.textproto")
    endif()
    add_library(${target} MODULE Plugin.cpp)
    target_link_libraries(${target} PRIVATE cd_fountains_core)
    target_compile_definitions(${target} PRIVATE CD_PLUGIN_BUILD CD_FOUNTAIN_ID="${id}" CD_FOUNTAIN_VERSION="${version}")
    target_compile_options(${target} PRIVATE /utf-8 /W4)
    set_target_properties(${target} PROPERTIES PREFIX "" OUTPUT_NAME plugin
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/${id}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/${id}"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/objects/${folder}"
        AUTOMOC OFF AUTOUIC OFF AUTORCC OFF MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    cd_asset_target(${target}_package ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${target}>/licenses"
        COMMAND $<TARGET_FILE:cd_fountains_sdk_tool> descriptor "${source}/plugin.textproto" "$<TARGET_FILE_DIR:${target}>/descriptor.pb"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${source}/plugin.textproto" "$<TARGET_FILE_DIR:${target}>/plugin.textproto"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${source}/preview.png" "$<TARGET_FILE_DIR:${target}>/preview.png"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${source}/preview-light.png" "$<TARGET_FILE_DIR:${target}>/preview-light.png"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${source}/preview-dark.png" "$<TARGET_FILE_DIR:${target}>/preview-dark.png"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${source}/preview-color.png" "$<TARGET_FILE_DIR:${target}>/preview-color.png"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/README.txt" "$<TARGET_FILE_DIR:${target}>/README.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CD_FOUNTAINS_LICENSE}" "$<TARGET_FILE_DIR:${target}>/licenses/CyberDesktopSDK-MIT.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CD_FOUNTAINS_BOX_LICENSE}" "$<TARGET_FILE_DIR:${target}>/licenses/Box2D-MIT.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/../../sdk/third_party/boost-LICENSE.txt" "$<TARGET_FILE_DIR:${target}>/licenses/Boost-BSL-1.0.txt"
        DEPENDS ${target} cd_fountains_sdk_tool "${source}/plugin.textproto" "${source}/preview.png"
            "${source}/preview-light.png" "${source}/preview-dark.png" "${source}/preview-color.png"
            "${CMAKE_CURRENT_SOURCE_DIR}/README.txt" "${CMAKE_CURRENT_SOURCE_DIR}/../../sdk/third_party/boost-LICENSE.txt" VERBATIM)
    list(APPEND packages ${target}_package)
endforeach()
add_custom_target(cd_fountains_packages DEPENDS ${packages})

add_executable(cd_fountains_tests EXCLUDE_FROM_ALL tools/Tests.cpp)
target_link_libraries(cd_fountains_tests PRIVATE cd_fountains_core CyberDesktopSDK::BackgroundReference d3d11)
target_compile_options(cd_fountains_tests PRIVATE /utf-8 /W4)
set_target_properties(cd_fountains_tests PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" DISABLE_PRECOMPILE_HEADERS ON UNITY_BUILD OFF)
