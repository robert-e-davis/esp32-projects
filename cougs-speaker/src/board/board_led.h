#pragma once

#include "esp_err.h"

#define LED_STRIP_LED_COUNT        7

void board_led_init(void);
esp_err_t board_led_set_hex_brightness(int index, uint32_t hex_color, uint8_t brightness_percent);
esp_err_t board_led_set_hex(int index, uint32_t hex_color);
esp_err_t board_led_strip_refresh(void);
