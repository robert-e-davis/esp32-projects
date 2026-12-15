#pragma once

#include "esp_codec_dev_defaults.h"
#include "driver/i2s_std.h"
#include "esp_err.h"

void board_i2s_init(void);
audio_codec_i2s_cfg_t get_i2s_tx_config();
audio_codec_i2s_cfg_t get_i2s_rx_config();
i2s_chan_handle_t get_i2s_rx_handle(void);
esp_err_t board_i2s_set_sample_rate(int sample_rate);