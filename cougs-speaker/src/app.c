#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app.h"
#include "board_led.h"
#include "board_i2c.h"

#include "esp_log.h"
#include "esp_check.h"

#include "iot_button.h"
#include "button_gpio.h"
#include "board_button.h"
#include "board_io_expander.h"
#include "board_sdcard.h"
#include "board_i2s.h"
#include "board_es8311.h"
#include "board_es7210.h"
#include "audio_player.h"
#include "audio_visualizer.h"
#include "speech.h"
#include "cpu_monitor.h"

static const char *TAG = "APP";

static void button_event_cb(void *arg, void *data)
{
    button_event_t event = iot_button_get_event(arg);
    ESP_LOGI(TAG, "%s", iot_button_get_event_str(event));
    if (BUTTON_PRESS_REPEAT == event || BUTTON_PRESS_REPEAT_DONE == event) {
        ESP_LOGI(TAG, "\tREPEAT[%d]", iot_button_get_repeat(arg));
    }

    if (BUTTON_PRESS_UP == event || BUTTON_LONG_PRESS_HOLD == event || BUTTON_LONG_PRESS_UP == event) {
        ESP_LOGI(TAG, "\tPressed Time[%"PRIu32"]", iot_button_get_pressed_time(arg));
    }

    if (BUTTON_MULTIPLE_CLICK == event) {
        ESP_LOGI(TAG, "\tMULTIPLE[%d]", (int)data);
    }
}

void play_wsu_fight_song()
{
    player_play("file://sdcard/wsu_fight_song.mp3");
}

#define BUTTON_IO_NUM  9
#define BUTTON_ACTIVE_LEVEL   0
void setup_buttons()
{
    const button_config_t btn_cfg = {0};
    const button_gpio_config_t btn_gpio_cfg = {
        .gpio_num = BUTTON_IO_NUM,
        .active_level = BUTTON_ACTIVE_LEVEL,
        .disable_pull = false,
    };

    button_handle_t btn = NULL;
    ESP_ERROR_CHECK(iot_button_new_gpio_device(&btn_cfg, &btn_gpio_cfg, &btn));
    
    iot_button_register_cb(btn, BUTTON_PRESS_DOWN, NULL, button_event_cb, NULL);
    iot_button_register_cb(btn, BUTTON_PRESS_UP, NULL, button_event_cb, NULL);
    iot_button_register_cb(btn, BUTTON_PRESS_REPEAT, NULL, button_event_cb, NULL);
    iot_button_register_cb(btn, BUTTON_PRESS_REPEAT_DONE, NULL, button_event_cb, NULL);
    iot_button_register_cb(btn, BUTTON_SINGLE_CLICK, NULL, button_event_cb, NULL);
    iot_button_register_cb(btn, BUTTON_DOUBLE_CLICK, NULL, button_event_cb, NULL);

    button_handle_t extio_btn = NULL;
    ESP_ERROR_CHECK(iot_button_new_extio_device(&btn_cfg, BOARD_BUTTON_NUM_1, &extio_btn));
    
    iot_button_register_cb(extio_btn, BUTTON_DOUBLE_CLICK, NULL, play_wsu_fight_song, NULL);

}


void app(void)
{
    board_led_init();
    board_i2c_init();
    board_io_expander_init();
    board_sdcard_init();
    board_i2s_init();
    board_es8311_init();
    board_es7210_init();

    setup_buttons();
    list_sd_files();
    audio_visualizer_init();  // Initialize visualizer BEFORE audio player
    audio_player_init();
    speech_recognition_init();

    // Initialize CPU monitor (10 second interval)
    cpu_monitor_init(10000);

    ESP_LOGI(TAG, "System initialized - LED controller running");

    // Main task just keeps running - LED control is handled by audio_visualizer task
    while (1)
    {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
