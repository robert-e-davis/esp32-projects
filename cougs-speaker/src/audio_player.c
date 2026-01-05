#include "audio_player.h"
#include "audio_visualizer.h"
#include "esp_log.h"
#include "esp_check.h"
#include "board_es8311.h"
#include "esp_audio_simple_player.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/timers.h"
#include "board_io_expander.h"
#include "esp_timer.h"
#include <sys/dirent.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

static const char *TAG = "AUDIO_PLAYER";

// Playlist queue structure
typedef struct {
    char **filenames;       // Array of filename strings
    uint16_t capacity;      // Total capacity of the queue
    uint16_t count;         // Current number of items
    uint16_t current_index; // Current playing index
} playlist_queue_t;

// Static variables
static playlist_queue_t playlist = {
    .filenames = NULL,
    .capacity = 0,
    .count = 0,
    .current_index = 0
};

static esp_asp_handle_t player_handle = NULL;
static esp_timer_handle_t next_song_timer = NULL;

static int s_play_sample_rate = 16000;
static int s_play_channel_format = 2;
static int s_bits_per_chan = 16;

// Forward declarations for internal functions
static void playlist_queue_clear(void);
static esp_err_t playlist_queue_init(uint16_t capacity);
static esp_err_t playlist_queue_add(const char *filename);
static const char* playlist_queue_get_current(void);
static esp_err_t playlist_queue_next(void);
static void playlist_queue_shuffle(void);

// ============================================================================
// Amplifier Control
// ============================================================================

void enable_audio_amplifier(void)
{
    board_io_expander_set_pin_level(EXTIO_POWER_AMPLIFIER_ENABLE_PIN, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
    ESP_LOGI(TAG, "Audio amplifier enabled");
}

void disable_audio_amplifier(void)
{
    board_io_expander_set_pin_level(EXTIO_POWER_AMPLIFIER_ENABLE_PIN, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    ESP_LOGI(TAG, "Audio amplifier disabled");
}

// ============================================================================
// Playlist Queue Management
// ============================================================================

// Initialize the playlist queue with a given capacity
static esp_err_t playlist_queue_init(uint16_t capacity) {
    if (playlist.filenames != NULL) {
        ESP_LOGW(TAG, "Playlist already initialized, clearing first");
        playlist_queue_clear();
    }

    playlist.filenames = (char **)malloc(capacity * sizeof(char *));
    if (playlist.filenames == NULL) {
        ESP_LOGE(TAG, "Failed to allocate memory for playlist");
        return ESP_ERR_NO_MEM;
    }

    playlist.capacity = capacity;
    playlist.count = 0;
    playlist.current_index = 0;

    ESP_LOGI(TAG, "Playlist queue initialized with capacity: %d", capacity);
    return ESP_OK;
}

// Add a filename to the playlist queue
static esp_err_t playlist_queue_add(const char *filename) {
    if (playlist.filenames == NULL) {
        ESP_LOGE(TAG, "Playlist not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    if (playlist.count >= playlist.capacity) {
        ESP_LOGE(TAG, "Playlist queue is full");
        return ESP_ERR_NO_MEM;
    }

    // Allocate memory for the filename string
    playlist.filenames[playlist.count] = (char *)malloc(strlen(filename) + 1);
    if (playlist.filenames[playlist.count] == NULL) {
        ESP_LOGE(TAG, "Failed to allocate memory for filename");
        return ESP_ERR_NO_MEM;
    }

    strcpy(playlist.filenames[playlist.count], filename);
    playlist.count++;

    ESP_LOGD(TAG, "Added to playlist [%d/%d]: %s", playlist.count, playlist.capacity, filename);
    return ESP_OK;
}

// Clear the playlist queue and free all memory
static void playlist_queue_clear(void) {
    if (playlist.filenames != NULL) {
        // Free each filename string
        for (uint16_t i = 0; i < playlist.count; i++) {
            if (playlist.filenames[i] != NULL) {
                free(playlist.filenames[i]);
                playlist.filenames[i] = NULL;
            }
        }
        // Free the array itself
        free(playlist.filenames);
        playlist.filenames = NULL;
    }

    playlist.capacity = 0;
    playlist.count = 0;
    playlist.current_index = 0;

    ESP_LOGI(TAG, "Playlist queue cleared");
}

// Get the current song filename
static const char* playlist_queue_get_current(void) {
    if (playlist.filenames == NULL || playlist.count == 0) {
        return NULL;
    }

    if (playlist.current_index >= playlist.count) {
        return NULL;
    }

    return playlist.filenames[playlist.current_index];
}

// Move to the next song in the queue
static esp_err_t playlist_queue_next(void) {
    if (playlist.filenames == NULL || playlist.count == 0) {
        ESP_LOGE(TAG, "Playlist is empty");
        return ESP_ERR_INVALID_STATE;
    }

    playlist.current_index++;
    if (playlist.current_index >= playlist.count) {
        playlist.current_index = 0; // Loop back to start
        ESP_LOGI(TAG, "Playlist wrapped to beginning");
    }

    ESP_LOGI(TAG, "Next song index: %d/%d", playlist.current_index + 1, playlist.count);
    return ESP_OK;
}

// Shuffle the playlist using Fisher-Yates algorithm
static void playlist_queue_shuffle(void) {
    if (playlist.filenames == NULL || playlist.count <= 1) {
        ESP_LOGI(TAG, "Playlist too small to shuffle");
        return;
    }

    // Seed random number generator with esp_timer
    uint32_t seed = (uint32_t)esp_timer_get_time();
    srand(seed);

    // Fisher-Yates shuffle
    for (uint16_t i = playlist.count - 1; i > 0; i--) {
        uint16_t j = rand() % (i + 1);

        // Swap filenames[i] and filenames[j]
        char *temp = playlist.filenames[i];
        playlist.filenames[i] = playlist.filenames[j];
        playlist.filenames[j] = temp;
    }

    ESP_LOGI(TAG, "Playlist shuffled (%d songs)", playlist.count);
}

// ============================================================================
// Audio Player Callbacks
// ============================================================================

// Timer callback to play the next song (called from timer context, not ISR)
static void next_song_timer_callback(void* arg)
{
    esp_err_t ret = playlist_queue_next();
    if (ret == ESP_OK) {
        const char *next_song = playlist_queue_get_current();
        if (next_song != NULL) {
            player_play(next_song);
        }
    }
}


static int mock_event_callback(esp_asp_event_pkt_t *event, void *ctx)
{
    if (event->type == ESP_ASP_EVENT_TYPE_MUSIC_INFO)
    {
        esp_asp_music_info_t info = {0};
        memcpy(&info, event->payload, event->payload_size);
        ESP_LOGI(TAG, "Get info, rate:%d, channels:%d, bits:%d ,bitrate = %d", info.sample_rate, info.channels, info.bits,info.bitrate);
    }
    else if (event->type == ESP_ASP_EVENT_TYPE_STATE)
    {
        esp_asp_state_t st = 0;
        memcpy(&st, event->payload, event->payload_size);

        ESP_LOGI(TAG, "Get State, %d,%s", st, esp_audio_simple_player_state_to_str(st));

        // Handle state changes, amplifier control, and LED modes
        if (st == ESP_ASP_STATE_FINISHED)
        {
            ESP_LOGI(TAG, "Song finished, playing next song");
            disable_audio_amplifier();
            led_controller_set_mode(LED_MODE_IDLE);

            // Use timer to defer playing next song (avoid blocking in callback)
            if (next_song_timer != NULL) {
                esp_timer_start_once(next_song_timer, 100000); // 100ms delay
            }
        }
        else if (st == ESP_ASP_STATE_RUNNING)
        {
            enable_audio_amplifier();
            led_controller_set_mode(LED_MODE_VISUALIZER);
            ESP_LOGI(TAG, "Playback running");
        }
        else if (st == ESP_ASP_STATE_PAUSED)
        {
            disable_audio_amplifier();
            led_controller_set_mode(LED_MODE_IDLE);
            ESP_LOGI(TAG, "Playback paused");
        }
        else if (st == ESP_ASP_STATE_STOPPED)
        {
            disable_audio_amplifier();
            led_controller_set_mode(LED_MODE_IDLE);
            ESP_LOGI(TAG, "Playback stopped");
        }
    }
    return 0;
}

esp_err_t esp_audio_play(const int16_t* data, int length, uint32_t ticks_to_wait)
{
    esp_codec_dev_handle_t player_device_handle = get_player_device_handle();
    esp_err_t ret = ESP_OK;
    if (!player_device_handle) {
        return ESP_FAIL;
    }

    int out_length= length;
    int audio_time = 1;
    audio_time *= (16000 / s_play_sample_rate);
    audio_time *= (2 / s_play_channel_format);

    int *data_out = NULL;
    if (s_bits_per_chan != 32) {
        out_length = length * 2;
        data_out = malloc(out_length);
        for (int i = 0; i < length / sizeof(int16_t); i++) {
            int ret = data[i];
            data_out[i] = ret << 16;
        }
    }

    int *data_out_1 = NULL;
    if (s_play_channel_format != 2 || s_play_sample_rate != 16000) {
        out_length *= audio_time;
        data_out_1 = malloc(out_length);
        int *tmp_data = NULL;
        if (data_out != NULL) {
            tmp_data = data_out;
        } else {
            tmp_data = (int *)data;
        }

        for (int i = 0; i < out_length / (audio_time * sizeof(int)); i++) {
            for (int j = 0; j < audio_time; j++) {
                data_out_1[audio_time * i + j] = tmp_data[i];
            }
        }
        if (data_out != NULL) {
            free(data_out);
            data_out = NULL;
        }
    }

    if (data_out != NULL) {
        ret = esp_codec_dev_write(player_device_handle, (void *)data_out, out_length);
        free(data_out);
    } else if (data_out_1 != NULL) {
        ret = esp_codec_dev_write(player_device_handle, (void *)data_out_1, out_length);
        free(data_out_1);
    } else {
        ret = esp_codec_dev_write(player_device_handle, (void *)data, length);
    }

    return ret;
}

static int out_data_callback(uint8_t *data, int data_size, void *ctx)
{
    // Feed audio samples to visualizer for FFT analysis
    audio_visualizer_process_samples((int16_t*)data, data_size / sizeof(int16_t));

    // Play the audio
    esp_audio_play((int16_t*)data, data_size, 500 / portTICK_PERIOD_MS);
    return 0;
}

// ============================================================================
// Public API Functions
// ============================================================================

esp_err_t audio_player_init() {

    esp_asp_cfg_t cfg = {
        .in.cb = NULL,
        .in.user_ctx = NULL,
        .out.cb = out_data_callback,
        .out.user_ctx = NULL,
    };

    esp_audio_simple_player_new(&cfg, &player_handle);
    esp_audio_simple_player_set_event(player_handle, mock_event_callback, NULL);

    // Create timer for auto-playing next song
    const esp_timer_create_args_t timer_args = {
        .callback = &next_song_timer_callback,
        .name = "next_song"
    };
    esp_err_t ret = esp_timer_create(&timer_args, &next_song_timer);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create next song timer");
        return ret;
    }

    ESP_LOGI(TAG, "Audio player initialized");
    return ESP_OK;
}

void player_play(const char* url) {
    esp_audio_simple_player_stop(player_handle);
    esp_err_t ret = esp_audio_simple_player_run(player_handle, url, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to play URL: %s, error: %d", url, ret);
    } else {
        ESP_LOGI(TAG, "Playing URL: %s", url);
    }
}

void player_stop(void) {
    esp_audio_simple_player_stop(player_handle);
    ESP_LOGI(TAG, "Playback stopped");
}

void player_pause(void) {
    esp_audio_simple_player_pause(player_handle);
    ESP_LOGI(TAG, "Playback paused");
}

void player_resume(void) {
    esp_audio_simple_player_resume(player_handle);
    ESP_LOGI(TAG, "Playback resumed");
}

void player_play_music() {
    const char* directory = "/sdcard/music";
    player_play_directory(directory);
}

void player_play_directory(const char* directory) {
    // Clear any existing playlist first
    playlist_queue_clear();

    DIR *dir = opendir(directory);
    if (dir == NULL) {
        ESP_LOGE(TAG, "Path: <%s> does not exist", directory);
        return;
    }

    // First pass: count MP3 files
    uint16_t fileCount = 0;
    struct dirent *entry;

    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_type == DT_REG) {
            const char *dot = strrchr(entry->d_name, '.');
            if (dot != NULL && dot != entry->d_name) {
                if (strcasecmp(dot, ".mp3") == 0) {
                    fileCount++;
                }
            }
        }
    }

    if (fileCount == 0) {
        ESP_LOGW(TAG, "No MP3 files found in %s", directory);
        closedir(dir);
        return;
    }

    ESP_LOGI(TAG, "Found %d MP3 files", fileCount);

    // Initialize playlist queue with the correct capacity
    esp_err_t ret = playlist_queue_init(fileCount);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize playlist queue");
        closedir(dir);
        return;
    }

    // Rewind directory to beginning for second pass
    rewinddir(dir);

    // Second pass: add files to playlist queue
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_type == DT_REG) {
            const char *dot = strrchr(entry->d_name, '.');
            if (dot != NULL && dot != entry->d_name) {
                if (strcasecmp(dot, ".mp3") == 0) {
                    // Build full URI: file:///sdcard/music/filename.mp3
                    char full_path[256];
                    int len = snprintf(full_path, sizeof(full_path), "file://%s/%s", directory, entry->d_name);

                    if (len < 0 || len >= sizeof(full_path)) {
                        ESP_LOGE(TAG, "Path too long for file: %s", entry->d_name);
                        continue;
                    }

                    // Add to playlist queue
                    ret = playlist_queue_add(full_path);
                    if (ret != ESP_OK) {
                        ESP_LOGE(TAG, "Failed to add file to playlist: %s", entry->d_name);
                    }
                }
            }
        }
    }

    closedir(dir);

    ESP_LOGI(TAG, "Playlist loaded with %d songs", playlist.count);

    // Start playing the first song
    const char *first_song = playlist_queue_get_current();
    if (first_song != NULL) {
        player_play(first_song);
    }
}

void player_play_directory_shuffle(const char* directory) {
    // Clear any existing playlist first
    playlist_queue_clear();

    DIR *dir = opendir(directory);
    if (dir == NULL) {
        ESP_LOGE(TAG, "Path: <%s> does not exist", directory);
        return;
    }

    // First pass: count MP3 files
    uint16_t fileCount = 0;
    struct dirent *entry;

    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_type == DT_REG) {
            const char *dot = strrchr(entry->d_name, '.');
            if (dot != NULL && dot != entry->d_name) {
                if (strcasecmp(dot, ".mp3") == 0) {
                    fileCount++;
                }
            }
        }
    }

    if (fileCount == 0) {
        ESP_LOGW(TAG, "No MP3 files found in %s", directory);
        closedir(dir);
        return;
    }

    ESP_LOGI(TAG, "Found %d MP3 files", fileCount);

    // Initialize playlist queue with the correct capacity
    esp_err_t ret = playlist_queue_init(fileCount);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize playlist queue");
        closedir(dir);
        return;
    }

    // Rewind directory to beginning for second pass
    rewinddir(dir);

    // Second pass: add files to playlist queue
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_type == DT_REG) {
            const char *dot = strrchr(entry->d_name, '.');
            if (dot != NULL && dot != entry->d_name) {
                if (strcasecmp(dot, ".mp3") == 0) {
                    // Build full URI: file:///sdcard/music/filename.mp3
                    char full_path[256];
                    int len = snprintf(full_path, sizeof(full_path), "file://%s/%s", directory, entry->d_name);

                    if (len < 0 || len >= sizeof(full_path)) {
                        ESP_LOGE(TAG, "Path too long for file: %s", entry->d_name);
                        continue;
                    }

                    // Add to playlist queue
                    ret = playlist_queue_add(full_path);
                    if (ret != ESP_OK) {
                        ESP_LOGE(TAG, "Failed to add file to playlist: %s", entry->d_name);
                    }
                }
            }
        }
    }

    closedir(dir);

    // Shuffle the playlist
    playlist_queue_shuffle();

    ESP_LOGI(TAG, "Shuffled playlist loaded with %d songs", playlist.count);

    // Start playing the first song (which is now random due to shuffle)
    const char *first_song = playlist_queue_get_current();
    if (first_song != NULL) {
        player_play(first_song);
    }
}

void player_next_song() {
    // Stop current playback first
    esp_audio_simple_player_stop(player_handle);

    esp_err_t ret = playlist_queue_next();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to advance to next song");
        return;
    }

    const char *next_song = playlist_queue_get_current();
    if (next_song != NULL) {
        player_play(next_song);
    } else {
        ESP_LOGE(TAG, "No song available to play");
    }
}

void increase_volume(void) {
    esp_codec_dev_handle_t codec_handle = get_player_device_handle();
    if (codec_handle) {
        // Get current volume, increase by 10, max at 100
        int current_vol = 0;
        esp_codec_dev_get_out_vol(codec_handle, &current_vol);
        int new_vol = current_vol + 10;
        if (new_vol > 100) {
            new_vol = 100;
        }
        esp_codec_dev_set_out_vol(codec_handle, new_vol);
        ESP_LOGI(TAG, "Volume increased: %d -> %d", current_vol, new_vol);
    }
}

void decrease_volume(void) {
    esp_codec_dev_handle_t codec_handle = get_player_device_handle();
    if (codec_handle) {
        // Get current volume, decrease by 10, min at 0
        int current_vol = 0;
        esp_codec_dev_get_out_vol(codec_handle, &current_vol);
        int new_vol = current_vol - 10;
        if (new_vol < 0) {
            new_vol = 0;
        }
        esp_codec_dev_set_out_vol(codec_handle, new_vol);
        ESP_LOGI(TAG, "Volume decreased: %d -> %d", current_vol, new_vol);
    }
}