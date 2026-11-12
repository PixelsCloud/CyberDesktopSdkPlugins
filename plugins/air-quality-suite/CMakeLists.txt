cmake_minimum_required(VERSION 3.21)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(CyberDesktopAirQuality VERSION 1.0.0 LANGUAGES CXX)
  find_package(CyberDesktopSDK 1 CONFIG REQUIRED)
endif()
if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Air quality plugins require Windows x64 MSVC /MT")
endif()
set(CMAKE_CXX_STANDARD 20)
find_package(nlohmann_json 3.12 CONFIG REQUIRED)
include("${CMAKE_CURRENT_LIST_DIR}/../common/SdkTool.cmake")
cd_plugin_sdk_tool(cd_air_sdk_tool CD_AIR_SDK_LICENSE)
add_library(cd_air_core STATIC Model.cpp Renderer.cpp ModernView.cpp Instance.cpp)
target_link_libraries(cd_air_core PUBLIC CyberDesktopSDK::SDK PRIVATE d2d1 dwrite windowscodecs ole32 shell32)
target_include_directories(cd_air_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../..")
target_compile_definitions(cd_air_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
target_compile_options(cd_air_core PRIVATE /utf-8 /W4)
set_target_properties(cd_air_core PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
foreach(size IN ITEMS 1x2 1x4 2x4)
  string(SUBSTRING ${size} 0 1 rows)
  string(SUBSTRING ${size} 2 1 columns)
  set(id "com.cyberdesktop.airquality.${size}")
  set(target "cd_air_${size}")
  add_library(${target} MODULE Plugin.cpp)
  target_link_libraries(${target} PRIVATE cd_air_core)
  target_compile_definitions(${target} PRIVATE CD_PLUGIN_BUILD CD_AIR_ID="${id}" CD_AIR_ROWS=${rows} CD_AIR_COLUMNS=${columns})
  target_compile_options(${target} PRIVATE /utf-8)
  target_link_options(${target} PRIVATE /INCREMENTAL:NO)
  set_target_properties(${target} PROPERTIES PREFIX "" OUTPUT_NAME plugin MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" AUTOMOC OFF AUTOUIC OFF AUTORCC OFF
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/${id}" LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/${id}"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/objects/${size}" PDB_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/symbols/${size}")
  cd_asset_target(${target}_package ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${target}>/licenses" "${CMAKE_BINARY_DIR}/air-quality-packages"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/packages/${size}/plugin.textproto" "$<TARGET_FILE_DIR:${target}>/plugin.textproto"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/README.txt" "$<TARGET_FILE_DIR:${target}>/README.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:${target}>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/licenses" "$<TARGET_FILE_DIR:${target}>/licenses"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CD_AIR_SDK_LICENSE}" "$<TARGET_FILE_DIR:${target}>/licenses/CyberDesktopSDK-MIT.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/packages/${size}/preview.png" "$<TARGET_FILE_DIR:${target}>/preview.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/packages/${size}/preview-light.png" "$<TARGET_FILE_DIR:${target}>/preview-light.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/packages/${size}/preview-dark.png" "$<TARGET_FILE_DIR:${target}>/preview-dark.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/packages/${size}/preview-color.png" "$<TARGET_FILE_DIR:${target}>/preview-color.png"
    COMMAND $<TARGET_FILE:cd_air_sdk_tool> descriptor "${CMAKE_CURRENT_SOURCE_DIR}/packages/${size}/plugin.textproto" "$<TARGET_FILE_DIR:${target}>/descriptor.pb"
    COMMAND $<TARGET_FILE:cd_air_sdk_tool> pack "$<TARGET_FILE_DIR:${target}>" "${CMAKE_BINARY_DIR}/air-quality-packages/${id}.cdpkg"
    DEPENDS ${target} cd_air_sdk_tool "${CMAKE_CURRENT_SOURCE_DIR}/packages/${size}/plugin.textproto" VERBATIM)
endforeach()
if(TARGET cd_sdk_tool_support)
add_executable(cd_air_design EXCLUDE_FROM_ALL tools/Design.cpp)
add_executable(cd_air_tests EXCLUDE_FROM_ALL tools/Tests.cpp)
target_link_libraries(cd_air_tests PRIVATE cd_air_core cd_sdk_tool_support nlohmann_json::nlohmann_json)
target_compile_options(cd_air_tests PRIVATE /utf-8 /W4)
set_target_properties(cd_air_tests PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
target_link_libraries(cd_air_design PRIVATE cd_air_core cd_sdk_tool_support)
target_compile_options(cd_air_design PRIVATE /utf-8 /W4)
set_target_properties(cd_air_design PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
endif()
if(TARGET Qt6::Widgets)
  find_package(Qt6 REQUIRED COMPONENTS Svg)
  add_executable(cd_air_rasterize EXCLUDE_FROM_ALL tools/Rasterize.cpp)
  target_link_libraries(cd_air_rasterize PRIVATE Qt6::Widgets Qt6::Svg)
  target_compile_options(cd_air_rasterize PRIVATE /utf-8)
  set_target_properties(cd_air_rasterize PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
endif()

# Implementations shared by this plugin family.
target_sources(cd_air_core PRIVATE MechanicalView.cpp)

include("${CMAKE_CURRENT_LIST_DIR}/../common/Artwork.cmake")
target_link_libraries(cd_air_core PUBLIC cd_mechanical_art)
