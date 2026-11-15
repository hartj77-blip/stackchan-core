# NFC cards for every tier that wants them: tap a card, the robot does what it
# says (nfc_cards.hpp), and the NFC cards app that writes them. Opt-in: a tier
# calls nfc::init and nfc_ui::init (not with its own reader task, like
# Server Bot's ID cards). Uses stackchan_media for the cards that play music.
idf_component_register(
    SRCS
        "nfc_cards.cpp"
        "nfc_remote.cpp"
        "nfc_screen.cpp"
    INCLUDE_DIRS "."
    REQUIRES
        stackchan_app
        stackchan_media
        json
    PRIV_REQUIRES
        stackchan_photo
        esp_timer
        nvs_flash
        esp_http_server
)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_20)
