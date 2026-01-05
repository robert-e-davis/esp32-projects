idf_component_register(SRCS "board_io_expander.c" "board_led.c" "board_i2c.c" "board_button.c" "board_sdcard.c" "board_i2s.c" "board_es8311.c" "board_es7210.c"
                    INCLUDE_DIRS "."
                    REQUIRES led_strip esp_driver_i2c esp_io_expander_tca95xx_16bit button fatfs sdmmc esp_driver_i2s esp_codec_dev)