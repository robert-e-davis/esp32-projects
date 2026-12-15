#pragma once


#include "esp_err.h"

esp_err_t board_sdcard_init(void);
void list_sd_files(void);
