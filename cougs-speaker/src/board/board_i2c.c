#include "board_i2c.h"
#include "driver/i2c_master.h"
#include "esp_log.h"

static const char *TAG = "BOARD_I2C";

#define I2C_MASTER_SCL_IO   GPIO_NUM_10         
#define I2C_MASTER_SDA_IO   GPIO_NUM_11          
#define I2C_MASTER_NUM      I2C_NUM_0 

i2c_master_bus_handle_t i2c_handle;

void board_i2c_init(void) {
   const i2c_master_bus_config_t bus_config = {
        .i2c_port = I2C_MASTER_NUM,
        .sda_io_num = I2C_MASTER_SDA_IO,
        .scl_io_num = I2C_MASTER_SCL_IO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
    };

    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_config, &i2c_handle));
    ESP_LOGI(TAG, "I2C master bus initialized");
}
