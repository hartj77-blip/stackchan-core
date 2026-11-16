file(GLOB _fonts "${CMAKE_CURRENT_LIST_DIR}/fonts/*.c")
idf_component_register(
    SRCS "src/theme.cpp" "src/fonts.cpp" "src/skin_default.cpp" "src/skin_aqua.cpp" "src/skin_luna.cpp"
         "src/skin_terminal.cpp" "src/skin_common.cpp" "src/luna_apps.cpp" "src/aqua_apps.cpp" "src/term_apps.cpp" "src/faces.cpp" "src/reading.cpp" "art/theme_art.cpp" ${_fonts}
    INCLUDE_DIRS "include"
    REQUIRES avatar_vm M5GFX
)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_20)
