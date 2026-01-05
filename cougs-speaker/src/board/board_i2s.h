#pragma once

#include "esp_codec_dev_defaults.h"
#include "driver/i2s_std.h"

void board_i2s_init(void);
audio_codec_i2s_cfg_t get_i2s_tx_config();
audio_codec_i2s_cfg_t get_i2s_rx_config();
i2s_chan_handle_t get_i2s_rx_handle(void);