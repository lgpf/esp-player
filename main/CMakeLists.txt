idf_component_register(SRCS "main.c" "hw.c" "player.c" "ui.c" "skin.c" "radio.c" "voice.c"
                       INCLUDE_DIRS "."
                       EMBED_TXTFILES "CONFIG.TXT"
                       REQUIRES esp_driver_spi esp_driver_i2c esp_driver_i2s esp_driver_gpio esp_driver_ledc
                                esp_driver_sdmmc sdmmc fatfs vfs esp_timer esp_codec_dev esp_psram
                                esp_wifi esp_netif esp_event nvs_flash esp_http_client json mbedtls helix_aac esp-sr)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-unused-function -Wno-misleading-indentation -Wno-format-truncation -Wno-missing-field-initializers)
