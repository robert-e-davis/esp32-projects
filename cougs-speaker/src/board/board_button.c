#include "board_button.h"
#include "esp_log.h"
#include "esp_err.h"

#include "button_interface.h"
#include "iot_button.h"
#include "board_io_expander.h"

static const char *TAG = "BOARD_BUTTON";

typedef struct {
    button_driver_t base;          
    board_io_expander_input_pin_t extio_num;
    uint8_t active_level;          
    int last_level;
} button_extio_obj;

static esp_err_t button_extio_del(button_driver_t *button_driver)
{
    button_extio_obj *extio_btn = __containerof(button_driver, button_extio_obj, base);
    free(extio_btn);
    return ESP_OK;
}

static uint8_t button_extio_get_key_level(button_driver_t *button_driver)
{
    button_extio_obj *extio_btn = __containerof(button_driver, button_extio_obj, base);
    int level = board_io_expander_get_level(extio_btn->extio_num);
    if (level < 0) {
        // Keep the last valid state; a failed read must not create a press.
        return extio_btn->last_level >= 0 && extio_btn->last_level == extio_btn->active_level;
    }
    if (level != extio_btn->last_level) {
        ESP_LOGI(TAG, "Button mask 0x%04x: raw level=%d (%s)",
                 (unsigned int)extio_btn->extio_num, level,
                 level == extio_btn->active_level ? "pressed" : "released");
        extio_btn->last_level = level;
    }
    return level == extio_btn->active_level ? 1 : 0;
}

esp_err_t iot_button_new_extio_device(const button_config_t *button_config, const board_button_num_t button_num, button_handle_t *ret_button)
{
    button_extio_obj *extio_btn = NULL;
    
    extio_btn = (button_extio_obj *)calloc(1, sizeof(button_extio_obj));
    if (!extio_btn) {
        ESP_LOGE(TAG, "No memory for extio button");
        return ESP_ERR_NO_MEM;
    }
    extio_btn->extio_num = button_num;
    extio_btn->active_level = 0;
    extio_btn->last_level = -1;
    
    extio_btn->base.get_key_level = button_extio_get_key_level;
    extio_btn->base.del = button_extio_del;

    esp_err_t ret = iot_button_create(button_config, &extio_btn->base, ret_button);
    if (ret != ESP_OK) {
        free(extio_btn);
        return ret;
    }

    return ESP_OK;
}

