# The media player for every tier: the engine (providers -> PCM / frames ->
# speaker / player screen), the themed player screen, the media_control tool,
# and music from the microSD card (sd_music.hpp). Opt-in: a tier calls
# media::init and sd_music::init. Needs stackchan_photo (the card).
idf_component_register(
    SRCS
        "media_player.cpp"
        "media_remote.cpp"
        "media_tools.cpp"
        "player_screen.cpp"
        "reading.cpp"
        "sd_avi.cpp"
        "sd_browser.cpp"
        "sd_m4a.cpp"
        "sd_music.cpp"
        "sd_provider.cpp"
        "sd_tags.cpp"
    INCLUDE_DIRS "."
    REQUIRES
        stackchan_app
        stackchan_photo
        json
    PRIV_REQUIRES
        M5Unified
        M5GFX
        esp_timer
        esp_wifi
        nvs_flash
        espressif__esp_audio_codec
        espressif__esp32-camera
        espressif__esp_jpeg
)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_20)
