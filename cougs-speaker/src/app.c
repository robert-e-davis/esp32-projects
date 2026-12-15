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
    const char *button_name = data ? (const char *)data : "Unknown button";
    ESP_LOGI(TAG, "%s: %s", button_name, iot_button_get_event_str(event));
    if (BUTTON_PRESS_REPEAT == event || BUTTON_PRESS_REPEAT_DONE == event) {
        ESP_LOGI(TAG, "\tREPEAT[%d]", iot_button_get_repeat(arg));
    }

    if (BUTTON_PRESS_UP == event || BUTTON_LONG_PRESS_HOLD == event || BUTTON_LONG_PRESS_UP == event) {
        ESP_LOGI(TAG, "\tPressed Time[%"PRIu32"]", iot_button_get_pressed_time(arg));
    }

    if (BUTTON_MULTIPLE_CLICK == event) {
        ESP_LOGI(TAG, "\tMULTIPLE[%d]", iot_button_get_repeat(arg));
    }
}

void play_wsu_fight_song()
{
    player_play("file://sdcard/wsu_fight_song.mp3");
}

static void key1_event_cb(void *arg, void *data)
{
    button_event_cb(arg, data);
    if (iot_button_get_event(arg) == BUTTON_DOUBLE_CLICK) {
        ESP_LOGI(TAG, "KEY1: requesting playback of wsu_fight_song.mp3");
        play_wsu_fight_song();
    }
}

static void register_button_events(button_handle_t button, button_cb_t callback, const char *name)
{
    const button_event_t events[] = {
        BUTTON_PRESS_DOWN, BUTTON_PRESS_UP,
        BUTTON_PRESS_REPEAT, BUTTON_PRESS_REPEAT_DONE,
        BUTTON_SINGLE_CLICK, BUTTON_DOUBLE_CLICK,
        BUTTON_LONG_PRESS_START, BUTTON_LONG_PRESS_UP,
    };
    for (size_t i = 0; i < sizeof(events) / sizeof(events[0]); ++i) {
        ESP_ERROR_CHECK(iot_button_register_cb(button, events[i], NULL, callback, (void *)name));
    }
    ESP_LOGI(TAG, "%s: event logging enabled", name);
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
    
    register_button_events(btn, button_event_cb, "GPIO9");

    button_handle_t extio_btn = NULL;
    ESP_ERROR_CHECK(iot_button_new_extio_device(&btn_cfg, BOARD_BUTTON_NUM_1, &extio_btn));
    
    register_button_events(extio_btn, key1_event_cb, "KEY1 (EXIO9)");

}


void app(void)
{
    board_led_init();
    board_i2c_init();
    board_io_expander_init();
    esp_err_t ret = board_sdcard_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Startup stopped: SD card is required for music and speech models");
        return;
    }
    board_i2s_init();
    if (board_es8311_init() != ESP_OK || board_es7210_init() != ESP_OK) {
        ESP_LOGE(TAG, "Startup stopped: audio codec initialization failed");
        return;
    }

    list_sd_files();
    if (audio_visualizer_init() != ESP_OK || audio_player_init() != ESP_OK) {
        ESP_LOGE(TAG, "Startup stopped: player or visualizer initialization failed");
        return;
    }
    setup_buttons();
    ret = speech_recognition_init();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Voice control unavailable (%s); button playback remains available", esp_err_to_name(ret));
    }

    // Initialize CPU monitor (10 second interval)
    if (cpu_monitor_init(10000) != ESP_OK) {
        ESP_LOGW(TAG, "CPU monitoring unavailable");
    }

    ESP_LOGI(TAG, "System initialized - button playback ready, voice control %s",
             ret == ESP_OK ? "ready" : "unavailable");

    // Main task just keeps running - LED control is handled by audio_visualizer task
    while (1)
    {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
