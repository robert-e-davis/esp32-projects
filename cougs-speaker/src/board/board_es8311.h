#pragma once

#include "esp_err.h"
#include "esp_codec_dev.h"

esp_err_t board_es8311_init(void);

esp_codec_dev_handle_t get_player_device_handle();

