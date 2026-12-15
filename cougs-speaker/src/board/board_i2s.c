#include "board_i2s.h"

#include "driver/i2s_std.h"
#include "driver/i2s_types.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"

static const char *TAG = "BOARD_I2S";

#define I2S_NUM I2S_NUM_1
#define SAMPLE_RATE     48000  // Professional audio standard
#define BITS_PER_SAMPLE I2S_DATA_BIT_WIDTH_32BIT
static i2s_chan_handle_t rx_handle = NULL;
static i2s_chan_handle_t tx_handle = NULL;
#define GPIO_I2S_MCLK     (GPIO_NUM_12)
#define GPIO_I2S_SCLK     (GPIO_NUM_13)
#define GPIO_I2S_LRCK     (GPIO_NUM_14)
#define GPIO_I2S_ASDOUT   (GPIO_NUM_15)
#define GPIO_I2S_DSDIN    (GPIO_NUM_16)
#define GPIO_PA_CTRL      (GPIO_NUM_NC)
#define VOLUME            60 

void board_i2s_init(void)
{
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true; // Auto clear the legacy data in the DMA buffer
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, &tx_handle, &rx_handle));

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(BITS_PER_SAMPLE, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = GPIO_I2S_MCLK,
            .bclk = GPIO_I2S_SCLK,
            .ws   = GPIO_I2S_LRCK,
            .dout = GPIO_I2S_DSDIN,
            .din  = GPIO_I2S_ASDOUT,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };

    ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx_handle, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx_handle, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(tx_handle));
    ESP_ERROR_CHECK(i2s_channel_enable(rx_handle));

    ESP_LOGI(TAG, "I2S initialized");

}


audio_codec_i2s_cfg_t get_i2s_tx_config()
{
    return (audio_codec_i2s_cfg_t) {
        .port = I2S_NUM,
        .rx_handle = NULL,
        .tx_handle = tx_handle,
    };
}

audio_codec_i2s_cfg_t get_i2s_rx_config()
{
    return (audio_codec_i2s_cfg_t) {
        .port = I2S_NUM,
        .rx_handle = rx_handle,
        .tx_handle = NULL,
    };
}

i2s_chan_handle_t get_i2s_rx_handle(void)
{
    return rx_handle;
}

esp_err_t board_i2s_set_sample_rate(int sample_rate)
{
    if (tx_handle == NULL || rx_handle == NULL) {
        ESP_LOGE(TAG, "I2S not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "Reconfiguring I2S to %d Hz", sample_rate);

    // Disable channels
    ESP_ERROR_CHECK(i2s_channel_disable(tx_handle));
    ESP_ERROR_CHECK(i2s_channel_disable(rx_handle));

    // Reconfigure with new sample rate
    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(sample_rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(BITS_PER_SAMPLE, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = GPIO_I2S_MCLK,
            .bclk = GPIO_I2S_SCLK,
            .ws   = GPIO_I2S_LRCK,
            .dout = GPIO_I2S_DSDIN,
            .din  = GPIO_I2S_ASDOUT,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };

    ESP_ERROR_CHECK(i2s_channel_reconfig_std_clock(tx_handle, &std_cfg.clk_cfg));
    ESP_ERROR_CHECK(i2s_channel_reconfig_std_clock(rx_handle, &std_cfg.clk_cfg));

    // Re-enable channels
    ESP_ERROR_CHECK(i2s_channel_enable(tx_handle));
    ESP_ERROR_CHECK(i2s_channel_enable(rx_handle));

    ESP_LOGI(TAG, "I2S reconfigured successfully");
    return ESP_OK;
}