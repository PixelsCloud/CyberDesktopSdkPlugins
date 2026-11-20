include_guard(GLOBAL)
add_library(cd_gradient_palette STATIC "${CMAKE_CURRENT_LIST_DIR}/GradientPalette.cpp")
target_include_directories(cd_gradient_palette PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../..")
target_compile_features(cd_gradient_palette PRIVATE cxx_std_20)
target_compile_options(cd_gradient_palette PRIVATE /utf-8 /W4)
set_target_properties(cd_gradient_palette PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
