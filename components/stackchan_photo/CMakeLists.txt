# The camera (GC0308), the microSD card and the photo booth: opt-in for a
# tier (photo.hpp). Server Bot excludes it (EXCLUDE_COMPONENTS).
idf_component_register(
    SRCS
        "camera.cpp"
        "sd_card.cpp"
        "photobooth_screen.cpp"
        "photo.cpp"
    INCLUDE_DIRS "."
    REQUIRES
        stackchan_app
        tl_expected
    PRIV_REQUIRES
        M5Unified
        M5GFX
        json
        esp_http_server
        esp_timer
        espressif__esp32-camera
        fatfs
        sdmmc
        esp_driver_sdspi
)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_20)
