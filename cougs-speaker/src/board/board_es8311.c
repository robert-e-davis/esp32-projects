#include "board_es8311.h"

#include "driver/i2s_std.h"
#include "driver/i2s_types.h"
#include "es8311_codec.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "driver/i2c_master.h"
#include "board_i2s.h"


static const char *TAG = "BOARD_ES8311";

static esp_codec_dev_handle_t player_device_handle = NULL;

#define SAMPLE_RATE     16000
#define BITS_PER_SAMPLE I2S_DATA_BIT_WIDTH_32BIT
#define GPIO_PA_CTRL    GPIO_NUM_NC
#define VOLUME          60

esp_err_t board_es8311_init(void)
{
    ESP_LOGI(TAG, "Initializing Audio Codecs via esp_codec_dev...");

    i2c_master_bus_handle_t i2c_handle = NULL;
    
    // Get I2C bus handle
    ESP_ERROR_CHECK(i2c_master_get_bus_handle(I2C_NUM_0, &i2c_handle));

    /* Create control interface with I2C bus handle */
    audio_codec_i2c_cfg_t i2c_cfg = {
        .addr = ES8311_CODEC_DEFAULT_ADDR,
        .bus_handle = i2c_handle
    };
    const audio_codec_ctrl_if_t *ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    assert(ctrl_if);

    /* Create data interface with I2S bus handle */
    audio_codec_i2s_cfg_t i2s_cfg = get_i2s_tx_config();

    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);
    assert(data_if);

    /* Create ES8311 interface handle */
    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();
    assert(gpio_if);

    es8311_codec_cfg_t es8311_cfg = {
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
        .ctrl_if = ctrl_if,
        .gpio_if = gpio_if,
        .pa_pin = GPIO_PA_CTRL,
        .use_mclk = false,
    };
    const audio_codec_if_t *es8311_if = es8311_codec_new(&es8311_cfg);
    assert(es8311_if);


    /* Create the top codec handle with ES8311 interface handle and data interface */
    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
        .codec_if = es8311_if,
        .data_if = data_if,
    };
    player_device_handle = esp_codec_dev_new(&dev_cfg);
    assert(player_device_handle);


    /* Specify the sample configurations and open the device */
    esp_codec_dev_sample_info_t sample_cfg = {
        .bits_per_sample = BITS_PER_SAMPLE,
        .channel = 2,
        .channel_mask = 0x03,
        .sample_rate = SAMPLE_RATE,
    };
    if (esp_codec_dev_open(player_device_handle, &sample_cfg) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "Open codec device failed");
        return ESP_FAIL;
    }

    /* Set the initial volume and gain */
    if (esp_codec_dev_set_out_vol(player_device_handle, VOLUME) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "set output volume failed");
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_codec_dev_handle_t get_player_device_handle()
{
    return player_device_handle;
}
