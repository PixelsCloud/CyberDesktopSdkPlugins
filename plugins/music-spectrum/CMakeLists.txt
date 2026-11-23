include("${CMAKE_CURRENT_LIST_DIR}/../common/SdkTool.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../common/GradientPalette.cmake")
cd_plugin_sdk_tool(cd_music_spectrum_sdk_tool CD_SPECTRUM_LICENSE)
cd_plugin_canvas_license(tweeny CD_SPECTRUM_TWEENY_LICENSE)
cd_plugin_canvas_license(yoga CD_SPECTRUM_YOGA_LICENSE)

add_library(cd_music_spectrum_core STATIC View.cpp Prism.cpp AzureRing.cpp MirrorSpectrum.cpp EchoPortal.cpp CarnivalOrb.cpp OrbitScore.cpp RoseCubes.cpp LightTunnel.cpp StageLights.cpp NeonEars.cpp SpectrumMotion.cpp DotWave.cpp PhotonString.cpp Topography.cpp Pattern.cpp HeartPattern.cpp Rhythm.cpp RhythmPainter.cpp Renderer.cpp Instance.cpp)
target_link_libraries(cd_music_spectrum_core PUBLIC CyberDesktopSDK::SDK PRIVATE
    cd_widget_core cd_percussion_audio cd_gradient_palette)
target_include_directories(cd_music_spectrum_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../..")
target_compile_options(cd_music_spectrum_core PRIVATE /utf-8 /W4)
set_target_properties(cd_music_spectrum_core PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/catalog.json" catalog)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/catalog.json")
set(packages)
string(JSON count LENGTH "${catalog}")
math(EXPR last "${count} - 1")
foreach(index RANGE 0 ${last})
    foreach(key folder id)
        string(JSON ${key} GET "${catalog}" ${index} ${key})
    endforeach()
    string(REPLACE "-" "_" target "cd_music_spectrum_${folder}")
    add_library(${target} MODULE Plugin.cpp)
    if(folder STREQUAL "neon-ears-4x2")
        target_sources(${target} PRIVATE packages/neon-ears-4x2/Portrait.rc)
        target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/packages/neon-ears-4x2")
    endif()
    target_link_libraries(${target} PRIVATE cd_music_spectrum_core)
    target_compile_definitions(${target} PRIVATE CD_PLUGIN_BUILD CD_SPECTRUM_ID="${id}")
    target_compile_options(${target} PRIVATE /utf-8 /W4)
    set_target_properties(${target} PROPERTIES PREFIX "" OUTPUT_NAME plugin
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/${id}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/${id}"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/objects/${folder}"
        AUTOMOC OFF AUTOUIC OFF AUTORCC OFF MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/packages/${folder}")
    cd_asset_target(${target}_package ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${target}>/licenses"
        COMMAND $<TARGET_FILE:cd_music_spectrum_sdk_tool> descriptor "${source}/plugin.textproto" "$<TARGET_FILE_DIR:${target}>/descriptor.pb"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${source}/plugin.textproto" "$<TARGET_FILE_DIR:${target}>/plugin.textproto"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${source}/preview.png" "$<TARGET_FILE_DIR:${target}>/preview.png"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${source}/preview-light.png" "$<TARGET_FILE_DIR:${target}>/preview-light.png"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${source}/preview-dark.png" "$<TARGET_FILE_DIR:${target}>/preview-dark.png"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${source}/preview-color.png" "$<TARGET_FILE_DIR:${target}>/preview-color.png"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/README.txt" "$<TARGET_FILE_DIR:${target}>/README.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CD_SPECTRUM_LICENSE}" "$<TARGET_FILE_DIR:${target}>/licenses/CyberDesktopSDK-MIT.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CD_SPECTRUM_TWEENY_LICENSE}" "$<TARGET_FILE_DIR:${target}>/licenses/Tweeny-MIT.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CD_SPECTRUM_YOGA_LICENSE}" "$<TARGET_FILE_DIR:${target}>/licenses/Yoga-MIT.txt"
        DEPENDS ${target} cd_music_spectrum_sdk_tool "${source}/plugin.textproto" "${source}/preview.png"
            "${source}/preview-light.png" "${source}/preview-dark.png" "${source}/preview-color.png"
            "${CMAKE_CURRENT_SOURCE_DIR}/README.txt" VERBATIM)
    list(APPEND packages ${target}_package)
endforeach()
add_custom_target(cd_music_spectrum_packages DEPENDS ${packages})
add_executable(cd_music_spectrum_tests EXCLUDE_FROM_ALL tools/Tests.cpp packages/neon-ears-4x2/Portrait.rc)
target_include_directories(cd_music_spectrum_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/packages/neon-ears-4x2")
set_source_files_properties(packages/neon-ears-4x2/Portrait.rc PROPERTIES OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/packages/neon-ears-4x2/artwork/portrait-256.bgra")
target_link_libraries(cd_music_spectrum_tests PRIVATE cd_music_spectrum_core d3d11)
target_compile_options(cd_music_spectrum_tests PRIVATE /utf-8 /W4)
set_target_properties(cd_music_spectrum_tests PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" DISABLE_PRECOMPILE_HEADERS ON UNITY_BUILD OFF)
