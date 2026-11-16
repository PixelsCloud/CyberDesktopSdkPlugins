include_guard(GLOBAL)
get_filename_component(cd_choreography_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
add_library(cd_fountain_choreography STATIC "${cd_choreography_root}/plugins/particle-fountains/Choreography.cpp"
    "${cd_choreography_root}/plugins/particle-fountains/AudioResponse.cpp")
target_include_directories(cd_fountain_choreography PUBLIC "${cd_choreography_root}")
target_compile_features(cd_fountain_choreography PUBLIC cxx_std_20)
target_compile_options(cd_fountain_choreography PRIVATE /utf-8 /W4)
set_target_properties(cd_fountain_choreography PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded
    AUTOMOC OFF AUTOUIC OFF AUTORCC OFF DISABLE_PRECOMPILE_HEADERS ON UNITY_BUILD OFF)
if(NOT TARGET cd_beat_audio)
    add_library(cd_beat_audio STATIC "${cd_choreography_root}/plugins/beat-machine/AudioMotion.cpp")
    target_include_directories(cd_beat_audio PUBLIC "${cd_choreography_root}")
    target_compile_features(cd_beat_audio PUBLIC cxx_std_20)
    target_compile_options(cd_beat_audio PRIVATE /utf-8 /W4)
    set_target_properties(cd_beat_audio PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded
        AUTOMOC OFF AUTOUIC OFF AUTORCC OFF DISABLE_PRECOMPILE_HEADERS ON UNITY_BUILD OFF)
endif()
