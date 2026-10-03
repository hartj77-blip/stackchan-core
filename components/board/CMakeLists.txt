set(_board_srcs
    "board.cpp"
    "io_expander_py32.cpp"
    "led_strip.cpp"
    "nekomimi_led_strip.cpp"
    "si12t_touch.cpp"
)

# espressif__led_strip drives the RMT-backed WS2812 chains (built-in status
# LED + the optional nekomimi / cat-ear chain). Small (~5 KiB) and always
# linked.
set(_board_priv_reqs driver espressif__led_strip)

idf_component_register(
    SRCS ${_board_srcs}
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "."
    REQUIRES
        M5Unified
        M5GFX
        tl_expected
    PRIV_REQUIRES ${_board_priv_reqs}
)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
