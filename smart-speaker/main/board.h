#pragma once

#include "led_strip.h"

// Hardware Definitions
#define LED_STRIP_GPIO_PIN       38  

// Set to 1 to use DMA for driving the LED strip, 0 otherwise
// Please note the RMT DMA feature is only available on chips e.g. ESP32-S3/P4
#define LED_STRIP_USE_DMA  0

#if LED_STRIP_USE_DMA
// Numbers of the LED in the strip
#define LED_STRIP_LED_COUNT 256
#define LED_STRIP_MEMORY_BLOCK_WORDS 1024 // this determines the DMA block size
#else
// Numbers of the LED in the strip
#define LED_STRIP_LED_COUNT 7
#define LED_STRIP_MEMORY_BLOCK_WORDS 0 // let the driver choose a proper memory block size automatically
#endif // LED_STRIP_USE_DMA

// 10MHz resolution, 1 tick = 0.1us (led strip needs a high resolution)
#define LED_STRIP_RMT_RES_HZ  (10 * 1000 * 1000)

// Function Prototype
void board_init(void);

esp_err_t board_led_set_hex(int index, uint32_t hex_color);
esp_err_t board_led_set_hex_brightness(int index, uint32_t hex_color, uint8_t brightness_percent);
esp_err_t board_led_strip_refresh(void);

typedef enum {
    BUTTON_1,
    BUTTON_2,
    BUTTON_3
} button_id_t;

typedef enum {
    BUTTON_EVENT_SHORT_PRESS,
    BUTTON_EVENT_LONG_PRESS
} button_event_t;

typedef void (*button_callback_t)(void);

void button_register_callback(button_id_t id, button_event_t type, button_callback_t callback);

void list_sd_files(void);

void player_play(const char* url);
void player_resume(void);
void player_pause(void);
void player_stop(void);