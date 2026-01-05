#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "board.h"
#include "esp_log.h"
#include "esp_err.h"

static const char *TAG = "MAIN";

static const int COLOR_CRIMSON = 0xA60F2D;
static const int COLOR_GRAY    = 0x4D4D4D;

void button_1_short_press_callback() {
    ESP_LOGI(TAG, "Button 1 short press detected");
}
void button_1_long_press_callback() {
    ESP_LOGI(TAG, "Button 1 long press detected");
}
void button_2_short_press_callback() {
    ESP_LOGI(TAG, "Button 2 short press detected");
}
void button_2_long_press_callback() {
    ESP_LOGI(TAG, "Button 2 long press detected");
}
void button_3_short_press_callback() {
    ESP_LOGI(TAG, "Button 3 short press detected");
}
void button_3_long_press_callback() {
    ESP_LOGI(TAG, "Button 3 long press detected");
}


void play_button_callback() {
    ESP_LOGI(TAG, "Play/Stop button pressed");
    player_play("file://sdcard/ASWEGO~1.MP3");
}


void app_main(void)
{
    board_init();

    list_sd_files();

    button_register_callback(BUTTON_1, BUTTON_EVENT_SHORT_PRESS, button_1_short_press_callback);
    button_register_callback(BUTTON_1, BUTTON_EVENT_LONG_PRESS, play_button_callback);
    button_register_callback(BUTTON_2, BUTTON_EVENT_SHORT_PRESS, button_2_short_press_callback);
    button_register_callback(BUTTON_2, BUTTON_EVENT_LONG_PRESS, button_2_long_press_callback);
    button_register_callback(BUTTON_3, BUTTON_EVENT_SHORT_PRESS, button_3_short_press_callback);
    button_register_callback(BUTTON_3, BUTTON_EVENT_LONG_PRESS, button_3_long_press_callback);
    

    int colors[LED_STRIP_LED_COUNT] = {COLOR_CRIMSON, COLOR_CRIMSON, COLOR_CRIMSON, COLOR_CRIMSON, COLOR_CRIMSON, COLOR_CRIMSON, COLOR_CRIMSON};

    int index = 0;

    ESP_LOGI(TAG, "Start blinking LED strip");
    while (1) {
        
            /* Set the LED pixel using RGB from 0 (0%) to 255 (100%) for each color */
            for (int i = 0; i < LED_STRIP_LED_COUNT; i++) {
                ESP_ERROR_CHECK(board_led_set_hex_brightness(i, colors[i], 5));
            }
            /* Refresh the strip to send data */
            ESP_ERROR_CHECK(board_led_strip_refresh());

            colors[index] = (colors[index] == COLOR_CRIMSON) ? COLOR_GRAY : COLOR_CRIMSON;
            index = (index + 1) % LED_STRIP_LED_COUNT;
        

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
