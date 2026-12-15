#include "board_es7210.h"

#include "board_i2s.h"
#include "driver/i2s_std.h"
#include "driver/i2s_types.h"
#include "esp_codec_dev_defaults.h"
#include "esp_codec_dev.h"
#include "esp_log.h"
#include "esp_check.h"
#include "driver/i2c_master.h"



static const char *TAG = "BOARD_ES7210";

#define ES7210_MIC_SELECTED (ES7210_SEL_MIC1 | ES7210_SEL_MIC2 | ES7210_SEL_MIC3 | ES7210_SEL_MIC4)
#define RECORD_VOLUME  30
#define SAMPLE_RATE     48000  // Must match speaker sample rate (shared I2S bus)
#define BITS_PER_SAMPLE I2S_DATA_BIT_WIDTH_32BIT

esp_err_t board_es7210_init(void)
{
    ESP_LOGI(TAG, "Initializing Audio Codecs via esp_codec_dev...");

    // incoming data interface
    audio_codec_i2s_cfg_t i2s_cfg = get_i2s_rx_config();
    
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);
    assert(data_if);

    i2c_master_bus_handle_t i2c_handle = NULL;
    
    // Get I2C bus handle
    ESP_ERROR_CHECK(i2c_master_get_bus_handle(I2C_NUM_0, &i2c_handle));

    // record control interface
    audio_codec_i2c_cfg_t i2c_cfg = {
        .addr = ES7210_CODEC_DEFAULT_ADDR,
        .bus_handle = i2c_handle
    };
    const audio_codec_ctrl_if_t *ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    assert(ctrl_if);

    /* Create ES7210 interface handle */
    es7210_codec_cfg_t es7210_cfg = {
        .ctrl_if = ctrl_if,
        .mic_selected = ES7210_MIC_SELECTED,
    };
    const audio_codec_if_t *es7210_if = es7210_codec_new(&es7210_cfg);
    assert(es7210_if);
   
    /* Create the top codec handle with ES7210 interface handle and data interface */
    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_IN,
        .codec_if = es7210_if,
        .data_if = data_if,
    };
    esp_codec_dev_handle_t codec_handle = esp_codec_dev_new(&dev_cfg);
    assert(codec_handle);

    
    esp_codec_dev_sample_info_t fs = {
        .sample_rate = SAMPLE_RATE,
        .channel = 2,
        .bits_per_sample = BITS_PER_SAMPLE,
    };
    if (esp_codec_dev_open(codec_handle, &fs) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "Open microphone codec failed");
        esp_codec_dev_delete(codec_handle);
        return ESP_FAIL;
    }


    if (esp_codec_dev_set_in_gain(codec_handle, RECORD_VOLUME) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "set input gain failed");
        esp_codec_dev_close(codec_handle);
        esp_codec_dev_delete(codec_handle);
        return ESP_FAIL;
    }
    
    // esp_codec_dev_set_in_gain(codec_handle, RECORD_VOLUME);
    //esp_codec_dev_set_in_channel_gain(codec_handle, ESP_CODEC_DEV_MAKE_CHANNEL_MASK(0), RECORD_VOLUME);
    //esp_codec_dev_set_in_channel_gain(codec_handle, ESP_CODEC_DEV_MAKE_CHANNEL_MASK(1), RECORD_VOLUME);
    //esp_codec_dev_set_in_channel_gain(codec_handle, ESP_CODEC_DEV_MAKE_CHANNEL_MASK(2), RECORD_VOLUME);
    //esp_codec_dev_set_in_channel_gain(codec_handle, ESP_CODEC_DEV_MAKE_CHANNEL_MASK(3), RECORD_VOLUME);
    
    return ESP_OK;
}
