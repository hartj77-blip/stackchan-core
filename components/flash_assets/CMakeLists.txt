# The core repo root (tools/ and assets/ live there, shared by every firmware).
get_filename_component(_CORE_DIR "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

idf_component_register(
    SRCS "flash_assets.cpp"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_partition
)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)

# --- Build the `assets` partition image and write it with `idf.py flash`
# (also `idf.py assets-flash` on its own). Must sit after
# idf_component_register(): add_custom_command isn't allowed while IDF is
# still collecting requirements.
#
# The balloon's IPA Gothic fonts come straight out of M5GFX's C source, so
# they stay in lockstep with the M5GFX submodule.
idf_component_get_property(_m5gfx_dir M5GFX COMPONENT_DIR)
set(_japan_c "${_m5gfx_dir}/src/lgfx/Fonts/IPA/lgfx_font_japan.c")
set(_pack "${_CORE_DIR}/tools/pack_assets.py")
set(_image "${CMAKE_BINARY_DIR}/assets.bin")

partition_table_get_partition_info(_assets_size "--partition-name assets" "size")
partition_table_get_partition_info(_assets_offset "--partition-name assets" "offset")
if(NOT _assets_size OR NOT _assets_offset)
    fail_at_build_time(flash_assets_bin "partitions.csv has no 'assets' partition")
    return()
endif()

add_custom_command(
    OUTPUT "${_image}"
    COMMAND ${PYTHON} "${_pack}" "${_image}" ${_assets_size}
        "font/japan_gothic_12=${_japan_c}:lgfx_font_japan_gothic_12"
        "font/japan_gothic_24=${_japan_c}:lgfx_font_japan_gothic_24"
    DEPENDS "${_pack}" "${_japan_c}"
    COMMENT "[flash_assets] packing assets.bin"
    VERBATIM
)
add_custom_target(flash_assets_bin ALL DEPENDS "${_image}")

idf_component_get_property(_main_args esptool_py FLASH_ARGS)
idf_component_get_property(_sub_args esptool_py FLASH_SUB_ARGS)
esptool_py_flash_target(assets-flash "${_main_args}" "${_sub_args}" ALWAYS_PLAINTEXT)
esptool_py_flash_to_partition(assets-flash "assets" "${_image}")
add_dependencies(assets-flash flash_assets_bin)

esptool_py_flash_to_partition(flash "assets" "${_image}")
add_dependencies(flash flash_assets_bin)
