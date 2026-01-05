#pragma once

#include "esp_err.h"

esp_err_t audio_player_init(void);
void player_play(const char* url);
void player_stop(void);
void player_play_music(void);
void player_play_directory(const char* directory);
void player_play_directory_shuffle(const char* directory);
void player_next_song(void);
void player_pause(void);
void player_resume(void);
void increase_volume(void);
void decrease_volume(void);