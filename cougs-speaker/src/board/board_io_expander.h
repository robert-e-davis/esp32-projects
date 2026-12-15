#pragma once

#include "esp_io_expander.h"
#include "esp_io_expander_tca95xx_16bit.h"
#include <stdint.h>

typedef enum {
    EXTIO_TOUCH_PANEL_INT_PIN = IO_EXPANDER_PIN_NUM_2,
    EXTIO_BUTTON_1 = IO_EXPANDER_PIN_NUM_9,  
    EXTIO_BUTTON_2 = IO_EXPANDER_PIN_NUM_10,
    EXTIO_BUTTON_3 = IO_EXPANDER_PIN_NUM_11,
} board_io_expander_input_pin_t;

typedef enum {
    EXTIO_POWER_AMPLIFIER_ENABLE_PIN = IO_EXPANDER_PIN_NUM_8
} board_io_expander_output_pin_t;


void board_io_expander_init(void);
// Returns 0 or 1 on success, -1 on an I2C read failure.
int board_io_expander_get_level(board_io_expander_input_pin_t pin_num);
void board_io_expander_set_pin_level(board_io_expander_output_pin_t pin_num, uint8_t level);

