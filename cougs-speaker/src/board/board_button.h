#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "board_io_expander.h"
#include "iot_button.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BOARD_BUTTON_NUM_1 = EXTIO_BUTTON_1,  
    BOARD_BUTTON_NUM_2 = EXTIO_BUTTON_2,
    BOARD_BUTTON_NUM_3 = EXTIO_BUTTON_3,
} board_button_num_t;

esp_err_t iot_button_new_extio_device(const button_config_t *button_config, const board_button_num_t button_num, button_handle_t *ret_button);

#ifdef __cplusplus
}
#endif 