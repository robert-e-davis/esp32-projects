#pragma once

#include <stdint.h>
#include "esp_err.h"

// Speech command IDs
typedef struct {
    uint32_t cmd_id;
    const char *text;
    const char *phoneme;
} sr_cmd_t;

enum {
    SR_CMD_FIGHT_FIGHT_FIGHT = 1,
    SR_CMD_GO_COOOUGS,
    SR_CMD_TOM_TUTTLE_FROM_TACOMA_WASHINGTON,
    SR_CMD_PLAY_MUSIC,
    SR_CMD_STOP,
    SR_CMD_PLAY_NEXT_SONG,
    SR_CMD_PAUSE,
    SR_CMD_RESUME,
    SR_CMD_INCREASE_VOLUME,
    SR_CMD_DECREASE_VOLUME,
    SR_CMD_MORE_COWBELL,
    SR_CMD_PLAY_COUNTRY_MUSIC
};

// Speech recognition initialization and task management
esp_err_t speech_recognition_init(void);
