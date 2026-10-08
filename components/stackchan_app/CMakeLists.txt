# The shared robot app: boot (robot.cpp, tier hooks), the face HUD, the
# screens framework and its screens (settings, quick panel, head, LEDs),
# the launcher, head / servo / LED / conversation tasks, the inner life and
# senses, the assistant's body tools, the worker and the remote API. A
# firmware tier's main calls stackchan::app::run(hooks) (tier.hpp).
idf_component_register(
    SRCS
        "actions.cpp"
        "app_launcher.cpp"
        "audio_owner.cpp"
        "battery.cpp"
        "bluetooth.cpp"
        "colour_wheel.cpp"
        "conversation_task.cpp"
        "face_config.cpp"
        "head.cpp"
        "head_screen.cpp"
        "hud.cpp"
        "input.cpp"
        "led_screen.cpp"
        "led_task.cpp"
        "life.cpp"
        "log_ring.cpp"
        "nfc_reader.cpp"
        "quick_panel.cpp"
        "remote.cpp"
        "render_task.cpp"
        "robot.cpp"
        "screens.cpp"
        "senses.cpp"
        "servo_limits.cpp"
        "servo_task.cpp"
        "settings_screen.cpp"
        "speech.cpp"
        "tools.cpp"
        "wifi_sta.cpp"
        "worker.cpp"
    INCLUDE_DIRS "."
    REQUIRES
        board
        scs_servo
        avatar
        avatar_vm
        ui_theme
        conversation
        config_service
        wifi_config_service
        tl_expected
        json
        esp_http_server
        esp_timer
        M5Unified
        M5GFX
    PRIV_REQUIRES
        flash_assets
        jtts
        espcoredump
        espressif__esp_audio_codec
        M5Unit-NFC
        M5UnitUnified
        M5Utility
        esp_psram
        driver
        nvs_flash
        esp_wifi
        esp_netif
        esp_event
        app_update
        lwip
        esp_http_client
)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_20)
