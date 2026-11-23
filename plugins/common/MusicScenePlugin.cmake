function(cd_music_scene_plugin target id)
    find_package(nlohmann_json CONFIG REQUIRED)
    include("${CMAKE_CURRENT_LIST_DIR}/../common/SdkTool.cmake")
    cd_plugin_sdk_tool(${target}_tool CD_MUSIC_SCENE_SDK_LICENSE)
    cd_plugin_json_license(CD_MUSIC_SCENE_JSON_LICENSE)
    if(NOT TARGET cd_music_scene_instance)
        add_library(cd_music_scene_instance STATIC "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/music-scene/Instance.cpp")
        target_include_directories(cd_music_scene_instance PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../..")
        target_link_libraries(cd_music_scene_instance PRIVATE CyberDesktopSDK::SDK nlohmann_json::nlohmann_json)
        target_compile_features(cd_music_scene_instance PRIVATE cxx_std_20)
        target_compile_definitions(cd_music_scene_instance PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
        target_compile_options(cd_music_scene_instance PRIVATE /utf-8 /W4)
        set_target_properties(cd_music_scene_instance PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
    endif()
    add_library(${target} MODULE Plugin.cpp)
    target_link_libraries(${target} PRIVATE cd_music_scene_instance CyberDesktopSDK::SDK)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../..")
    target_compile_definitions(${target} PRIVATE CD_PLUGIN_BUILD NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_compile_options(${target} PRIVATE /utf-8 /W4)
    set_target_properties(${target} PROPERTIES PREFIX "" OUTPUT_NAME plugin
        MSVC_RUNTIME_LIBRARY MultiThreaded AUTOMOC OFF AUTOUIC OFF AUTORCC OFF
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/${id}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/${id}")
    set(input "${CMAKE_CURRENT_BINARY_DIR}/package-input")
    cd_asset_target(${target}_package ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${input}/licenses"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:${target}>" "${input}/plugin.dll"
        COMMAND $<TARGET_FILE:${target}_tool> descriptor "${CMAKE_CURRENT_SOURCE_DIR}/plugin.textproto" "${input}/descriptor.pb"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/plugin.textproto" "${input}/plugin.textproto"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/README.txt" "${input}/README.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/preview.png" "${input}/preview.png"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/preview-dark.png" "${input}/preview-dark.png"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/preview-light.png" "${input}/preview-light.png"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/preview-color.png" "${input}/preview-color.png"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CD_MUSIC_SCENE_SDK_LICENSE}" "${input}/licenses/SDK-MIT.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CD_MUSIC_SCENE_JSON_LICENSE}" "${input}/licenses/Nlohmann-JSON-MIT.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${input}" "$<TARGET_FILE_DIR:${target}>"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/music-scene-packages"
        COMMAND $<TARGET_FILE:${target}_tool> pack "${input}" "${CMAKE_BINARY_DIR}/music-scene-packages/${id}.cdpkg"
        DEPENDS ${target} ${target}_tool "${CMAKE_CURRENT_SOURCE_DIR}/plugin.textproto"
            "${CMAKE_CURRENT_SOURCE_DIR}/README.txt" "${CMAKE_CURRENT_SOURCE_DIR}/preview.png"
            "${CMAKE_CURRENT_SOURCE_DIR}/preview-dark.png" "${CMAKE_CURRENT_SOURCE_DIR}/preview-light.png"
            "${CMAKE_CURRENT_SOURCE_DIR}/preview-color.png" VERBATIM)
endfunction()
