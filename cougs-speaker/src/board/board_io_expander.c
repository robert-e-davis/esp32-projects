#include "board_io_expander.h"

#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_io_expander_tca95xx_16bit.h"

static const char *TAG = "BOARD_IO_EXPANDER";

#define EXPANDER_I2C_ADDRESS      ESP_IO_EXPANDER_I2C_TCA9555_ADDRESS_000

static esp_io_expander_handle_t io_expander_handle = NULL;


void board_io_expander_init(void) {
    
    i2c_master_bus_handle_t i2c_handle = NULL;
    
    // Get I2C bus handle
    ESP_ERROR_CHECK(i2c_master_get_bus_handle(I2C_NUM_0, &i2c_handle));

    // create IO expander
    ESP_ERROR_CHECK(esp_io_expander_new_i2c_tca95xx_16bit(i2c_handle, EXPANDER_I2C_ADDRESS, &io_expander_handle));

    // Configure output pins
    ESP_ERROR_CHECK(esp_io_expander_set_dir(io_expander_handle, 
        (
            IO_EXPANDER_PIN_NUM_0 | // LCD Reset
            IO_EXPANDER_PIN_NUM_1 | // Touch Panel Reset
            IO_EXPANDER_PIN_NUM_5 | // Camera Power Down
            IO_EXPANDER_PIN_NUM_6 | // Camera Select
            IO_EXPANDER_PIN_NUM_8   // Audio Amplifier Enable
        ), IO_EXPANDER_OUTPUT));

    // Configure input pins
    ESP_ERROR_CHECK(esp_io_expander_set_dir(io_expander_handle,    
            EXTIO_TOUCH_PANEL_INT_PIN |  EXTIO_BUTTON_1  |  EXTIO_BUTTON_2 | EXTIO_BUTTON_3, 
            IO_EXPANDER_INPUT));

    ESP_LOGI(TAG, "TCA9555 device initialized");
}

int board_io_expander_get_level(board_io_expander_input_pin_t pin_num) {
    static bool read_failed;
    uint32_t level_mask = 0;
    esp_err_t ret = esp_io_expander_get_level(io_expander_handle, pin_num, &level_mask);
    if (ret != ESP_OK) {
        if (!read_failed) {
            ESP_LOGE(TAG, "Button input read failed: %s", esp_err_to_name(ret));
        }
        read_failed = true;
        return -1;
    }
    if (read_failed) {
        ESP_LOGI(TAG, "Button input reads recovered");
        read_failed = false;
    }
    return (level_mask & pin_num) ? 1 : 0;
}

void board_io_expander_set_pin_level(board_io_expander_output_pin_t pin_num, uint8_t level) {
    esp_err_t ret = esp_io_expander_set_level(io_expander_handle, pin_num, level);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Output write failed: %s", esp_err_to_name(ret));
    }
}
