#include "audio_player.h"
#include "audio_visualizer.h"
#include "esp_log.h"
#include "esp_check.h"
#include "board_es8311.h"
#include "esp_audio_simple_player.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <stdatomic.h>
#include <limits.h>
#include "board_io_expander.h"
#include "esp_timer.h"
#include <dirent.h>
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
typedef enum {
    PLAYER_PLAY, PLAYER_DIRECTORY, PLAYER_SHUFFLE, PLAYER_STOP,
    PLAYER_PAUSE, PLAYER_RESUME, PLAYER_NEXT, PLAYER_VOLUME_UP, PLAYER_VOLUME_DOWN
} player_command_type_t;

typedef struct {
    player_command_type_t type;
    char path[512];
} player_command_t;

static QueueHandle_t command_queue;
static bool playlist_active;  // Owned exclusively by player_control_task.
static bool pipeline_started;
static atomic_bool invalid_audio;
static void player_control_task(void *arg);
static void play_url(const char *url);
static void load_directory(const char *directory, bool shuffle);
static void next_song(void);
static void change_volume(int delta);

static int s_bits_per_chan = 32;        // Codec is configured for 32-bit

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

static int player_event_callback(esp_asp_event_pkt_t *event, void *ctx)
{
    if (event == NULL || event->payload == NULL) {
        return -1;
    }
    if (event->type == ESP_ASP_EVENT_TYPE_MUSIC_INFO)
    {
        esp_asp_music_info_t info = {0};
        if (event->payload_size != sizeof(info)) {
            ESP_LOGE(TAG, "Invalid music info payload size: %d", event->payload_size);
            return -1;
        }
        memcpy(&info, event->payload, sizeof(info));
        ESP_LOGI(TAG, "MP3 native info - rate:%d, channels:%d, bits:%d, bitrate:%d",
                 info.sample_rate, info.channels, info.bits, info.bitrate);

        // Support common sample rates (codec is fixed at 48kHz)
        if (info.sample_rate != 48000 && info.sample_rate != 44100) {
            ESP_LOGE(TAG, "Unsupported sample rate: %d Hz (only 44.1kHz and 48kHz supported)", info.sample_rate);
            ESP_LOGE(TAG, "Stopping playback - please use 44.1kHz or 48kHz MP3s");
            atomic_store(&invalid_audio, true);
        }
    }
    else if (event->type == ESP_ASP_EVENT_TYPE_STATE)
    {
        esp_asp_state_t st = 0;
        if (event->payload_size != sizeof(st)) {
            ESP_LOGE(TAG, "Invalid player state payload size: %d", event->payload_size);
            return -1;
        }
        memcpy(&st, event->payload, sizeof(st));

        ESP_LOGI(TAG, "Get State, %d,%s", st, esp_audio_simple_player_state_to_str(st));

        // Handle state changes, amplifier control, and LED modes
        if (st == ESP_ASP_STATE_FINISHED)
        {
            ESP_LOGI(TAG, "Song finished");
            disable_audio_amplifier();
            led_controller_set_mode(LED_MODE_IDLE);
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

    // Convert 16-bit samples to 32-bit if needed (codec is configured for 32-bit)
    size_t out_length = length;
    int32_t *data_out = NULL;

    if (s_bits_per_chan != 16) {
        // Convert 16-bit to 32-bit by left-shifting
        // Input: length bytes of 16-bit samples
        // Output: length * 2 bytes of 32-bit samples
        out_length = length * 2;
        data_out = malloc(out_length);
        if (data_out == NULL) {
            ESP_LOGE(TAG, "Failed to allocate memory for bit conversion");
            return ESP_ERR_NO_MEM;
        }

        // Convert each 16-bit sample to 32-bit
        int num_samples = length / sizeof(int16_t);
        for (int i = 0; i < num_samples; i++) {
            data_out[i] = (int32_t)data[i] * 65536;
        }

        ret = esp_codec_dev_write(player_device_handle, (void *)data_out, out_length);
        free(data_out);
    } else {
        // No conversion needed, write directly
        ret = esp_codec_dev_write(player_device_handle, (void *)data, length);
    }

    return ret;
}

static int out_data_callback(uint8_t *data, int data_size, void *ctx)
{
    // Feed audio samples to visualizer for FFT analysis
    audio_visualizer_process_samples((int16_t*)data, data_size / sizeof(int16_t));

    // Play the audio
    esp_err_t ret = esp_audio_play((int16_t*)data, data_size, 500 / portTICK_PERIOD_MS);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Audio output failed: %s", esp_err_to_name(ret));
        atomic_store(&invalid_audio, true);
        return -1;
    }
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

    if (command_queue != NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    command_queue = xQueueCreate(8, sizeof(player_command_t));
    if (command_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t ret = esp_audio_simple_player_new(&cfg, &player_handle);
    if (ret != ESP_OK) {
        goto fail;
    }
    ret = esp_audio_simple_player_set_event(player_handle, player_event_callback, NULL);
    if (ret != ESP_OK) {
        goto fail;
    }
    if (xTaskCreate(player_control_task, "player_control", 6144, NULL, 5, NULL) != pdPASS) {
        ret = ESP_ERR_NO_MEM;
        goto fail;
    }
    ESP_LOGI(TAG, "Audio player initialized with serialized command queue");
    return ESP_OK;

fail:
    if (player_handle != NULL) {
        esp_audio_simple_player_destroy(player_handle);
        player_handle = NULL;
    }
    vQueueDelete(command_queue);
    command_queue = NULL;
    return ret;
}

static void submit_command(player_command_type_t type, const char *path)
{
    if (command_queue == NULL) {
        ESP_LOGE(TAG, "Audio player is not initialized");
        return;
    }
    player_command_t command = {.type = type};
    if (path != NULL) {
        int n = snprintf(command.path, sizeof(command.path), "%s", path);
        if (n < 0 || n >= sizeof(command.path)) {
            ESP_LOGE(TAG, "Playback path is too long");
            return;
        }
    }
    if (xQueueSend(command_queue, &command, 0) != pdTRUE) {
        ESP_LOGE(TAG, "Playback command queue is full; command %d rejected", type);
    }
}

static esp_err_t stop_playback(void)
{
    if (!pipeline_started) {
        return ESP_OK;
    }
    esp_err_t ret = esp_audio_simple_player_stop(player_handle);
    if (ret == ESP_OK) {
        pipeline_started = false;
    } else {
        ESP_LOGE(TAG, "Failed to stop playback: %d", ret);
    }
    return ret;
}

static void play_url(const char *url)
{
    if (stop_playback() != ESP_OK) {
        return;
    }
    atomic_store(&invalid_audio, false);
    esp_err_t ret = esp_audio_simple_player_run(player_handle, url, NULL);
    if (ret != ESP_OK) {
        playlist_active = false;
        ESP_LOGE(TAG, "Failed to play URL: %s, error: %d", url, ret);
    } else {
        pipeline_started = true;
        ESP_LOGI(TAG, "Playing URL: %s", url);
    }
}

static void player_control_task(void *arg)
{
    player_command_t command;
    while (true) {
        // User commands take precedence over automatic playlist advancement.
        if (xQueueReceive(command_queue, &command, pdMS_TO_TICKS(100)) == pdTRUE) {
            esp_err_t ret = ESP_OK;
            switch (command.type) {
            case PLAYER_PLAY:
                playlist_active = false;
                if (stop_playback() == ESP_OK) {
                    playlist_queue_clear();
                    play_url(command.path);
                }
                break;
            case PLAYER_DIRECTORY:
            case PLAYER_SHUFFLE:
                playlist_active = false;
                if (stop_playback() == ESP_OK) {
                    load_directory(command.path, command.type == PLAYER_SHUFFLE);
                }
                break;
            case PLAYER_STOP:
                playlist_active = false;
                ret = stop_playback();
                break;
            case PLAYER_PAUSE:
                ret = esp_audio_simple_player_pause(player_handle);
                break;
            case PLAYER_RESUME:
                ret = esp_audio_simple_player_resume(player_handle);
                break;
            case PLAYER_NEXT:
                next_song();
                break;
            case PLAYER_VOLUME_UP:
                change_volume(10);
                break;
            case PLAYER_VOLUME_DOWN:
                change_volume(-10);
                break;
            }
            if (ret != ESP_OK) {
                ESP_LOGE(TAG, "Playback command %d failed: %d", command.type, ret);
            }
        }
        if (atomic_exchange(&invalid_audio, false)) {
            playlist_active = false;
            stop_playback();
        }
        if (playlist_active && uxQueueMessagesWaiting(command_queue) == 0) {
            esp_asp_state_t state;
            if (esp_audio_simple_player_get_state(player_handle, &state) == ESP_OK) {
                if (state == ESP_ASP_STATE_FINISHED) {
                    next_song();
                } else if (state == ESP_ASP_STATE_ERROR || state == ESP_ASP_STATE_STOPPED) {
                    playlist_active = false;
                }
            }
        }
    }
}

void player_play(const char *url) { if (url) submit_command(PLAYER_PLAY, url); }
void player_stop(void) { submit_command(PLAYER_STOP, NULL); }
void player_pause(void) { submit_command(PLAYER_PAUSE, NULL); }
void player_resume(void) { submit_command(PLAYER_RESUME, NULL); }
void player_next_song(void) { submit_command(PLAYER_NEXT, NULL); }
void player_play_directory(const char *path) { if (path) submit_command(PLAYER_DIRECTORY, path); }
void player_play_directory_shuffle(const char *path) { if (path) submit_command(PLAYER_SHUFFLE, path); }
void increase_volume(void) { submit_command(PLAYER_VOLUME_UP, NULL); }
void decrease_volume(void) { submit_command(PLAYER_VOLUME_DOWN, NULL); }

void player_play_music() {
    const char* directory = "/sdcard/music";
    player_play_directory(directory);
}

static void load_directory(const char* directory, bool shuffle) {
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
                    if (fileCount == UINT16_MAX) {
                        ESP_LOGE(TAG, "Too many MP3 files in directory");
                        closedir(dir);
                        return;
                    }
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
                    char full_path[512];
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

    if (shuffle) {
        playlist_queue_shuffle();
    }
    // Start playing the first song
    const char *first_song = playlist_queue_get_current();
    if (first_song != NULL) {
        playlist_active = true;
        play_url(first_song);
    }
}

static void next_song(void) {
    if (!playlist_active || playlist.count == 0) {
        ESP_LOGW(TAG, "No active playlist");
        return;
    }
    if (stop_playback() != ESP_OK) {
        return;
    }
    esp_err_t ret = playlist_queue_next();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to advance to next song");
        return;
    }

    const char *next_song = playlist_queue_get_current();
    if (next_song != NULL) {
        play_url(next_song);
    } else {
        ESP_LOGE(TAG, "No song available to play");
    }
}

static void change_volume(int delta)
{
    esp_codec_dev_handle_t codec = get_player_device_handle();
    int current = 0;
    if (codec == NULL || esp_codec_dev_get_out_vol(codec, &current) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "Failed to read volume");
        return;
    }
    int volume = current + delta;
    if (volume > 100) volume = 100;
    if (volume < 0) volume = 0;
    if (esp_codec_dev_set_out_vol(codec, volume) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "Failed to set volume");
        return;
    }
    ESP_LOGI(TAG, "Volume changed: %d -> %d", current, volume);
}
