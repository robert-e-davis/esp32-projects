#include "speech.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_check.h"
#include "board_led.h"
#include "board_i2s.h"
#include "audio_player.h"
#include "audio_visualizer.h"
#include "esp_mn_speech_commands.h"
#include "esp_mn_iface.h"
#include "esp_mn_models.h"
#include "esp_wn_iface.h"
#include "esp_wn_models.h"
#include "model_path.h"
#include "speech_decimator.h"
#include <stdlib.h>
#include <string.h>

static const char *TAG = "SPEECH";

// Downsampling configuration: 48kHz → 16kHz
#define MIC_SAMPLE_RATE 48000
#define SR_SAMPLE_RATE  16000
#define DECIMATION_RATIO (MIC_SAMPLE_RATE / SR_SAMPLE_RATE)

// Speech command database
static const sr_cmd_t sr_commands[] = {
    { 1, "fight fight fight", "FiT FiT FiT"},
    { 2, "go cooougs", "Gb KoGcS"},
    { 3, "tom tuttle from tacoma washington", "TnM TcTcL FRcM TcKbMc WnsglTcN"},
    { 4, "play music", "PLd MYoZgK"},
    { 5, "stop", "STnP"},
    { 6, "play next song", "PLd NfKST Sel"},
    { 7, "pause", "PeZ"},
    { 8, "resume", "RfZcMd"},
    { 9, "increase volume", "gNKRmS VnLYoM"},
    { 10, "decrease volume", "DmKRmS VnLYoM"},
    { 11, "more cowbell", "MeR KtBfL"},
    { 12, "play country music", "PLd KcNTRm MYoZgK"}
};

#define SR_CMD_NUM (sizeof(sr_commands) / sizeof(sr_cmd_t))

// Speech recognition state
static model_iface_data_t *g_model_data = NULL;
static esp_mn_iface_t *g_multinet = NULL;

// WakeNet state
static model_iface_data_t *g_wakenet_model_data = NULL;
static const esp_wn_iface_t *g_wakenet = NULL;
static bool g_wake_word_detected;
static int g_audio_chunksize;
static int16_t *g_audio_buffer;
static int32_t *g_i2s_buffer;
static bool g_speech_started;

static void speech_cleanup(void)
{
    free(g_audio_buffer);
    free(g_i2s_buffer);
    g_audio_buffer = NULL;
    g_i2s_buffer = NULL;
    if (g_multinet && g_model_data) {
        esp_mn_commands_free();
        g_multinet->destroy(g_model_data);
        g_model_data = NULL;
    }
    if (g_wakenet && g_wakenet_model_data) {
        g_wakenet->destroy(g_wakenet_model_data);
        g_wakenet_model_data = NULL;
    }
}

// Forward declarations
static void play_wsu_fight_song(void);
static void play_washington_state_fight_song(void);
static void play_tom_tuttle_song(void);
static void stop_playing(void);

// Audio playback wrappers
static void play_wsu_fight_song(void)
{
    player_play("file://sdcard/wsu_fight_song.mp3");
}

static void play_washington_state_fight_song(void)
{
    player_play("file://sdcard/Washington State University Fight Song.mp3");
}

static void play_tom_tuttle_song(void)
{
    player_play("file://sdcard/WSU Cougar Fight Song by Tom Tuttle from Tacoma.mp3");
}

static void stop_playing(void)
{
    player_stop();
}

// Speech recognition handler task
static void sr_handler_task(void *pvParam)
{
    (void)pvParam; // Unused, we use global state instead
    model_iface_data_t *model_data = g_model_data;
    esp_mn_iface_t *multinet = g_multinet;
    model_iface_data_t *wakenet_model_data = g_wakenet_model_data;
    const esp_wn_iface_t *wakenet = g_wakenet;

    const int audio_chunksize = g_audio_chunksize;
    int16_t *buffer = g_audio_buffer;
    int32_t *i2s_buffer = g_i2s_buffer;
    i2s_chan_handle_t rx_handle = get_i2s_rx_handle();
    speech_decimator_t decimator = {0};
    size_t pending_bytes = 0;
    size_t out_idx = 0;
    ESP_LOGI(TAG, "Speech stream: 48kHz stereo -> 16kHz mono, chunk=%d", audio_chunksize);

    while (true) {
        // Request only frames needed to complete this recognition chunk. Partial
        // reads (including a trailing partial stereo frame) carry into the next read.
        size_t frames_needed = (audio_chunksize - out_idx) * DECIMATION_RATIO - decimator.frames;
        size_t bytes_to_read = frames_needed * 2 * sizeof(int32_t) - pending_bytes;
        size_t bytes_read = 0;
        esp_err_t ret = i2s_channel_read(rx_handle, (uint8_t *)i2s_buffer + pending_bytes,
                                       bytes_to_read, &bytes_read, pdMS_TO_TICKS(1000));
        size_t total_bytes = pending_bytes + bytes_read;
        size_t frame_count = total_bytes / (2 * sizeof(int32_t));
        for (size_t i = 0; i < frame_count; ++i) {
            int16_t sample;
            if (speech_decimator_push(&decimator, i2s_buffer[i * 2], i2s_buffer[i * 2 + 1], &sample)) {
                buffer[out_idx++] = sample;
            }
        }
        pending_bytes = total_bytes % (2 * sizeof(int32_t));
        memmove(i2s_buffer, (uint8_t *)i2s_buffer + frame_count * 2 * sizeof(int32_t), pending_bytes);
        if (ret != ESP_OK && ret != ESP_ERR_TIMEOUT) {
            ESP_LOGE(TAG, "I2S read failed: %s", esp_err_to_name(ret));
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        if (out_idx != audio_chunksize) {
            continue;
        }
        out_idx = 0;

        // Two-stage detection: WakeNet first, then MultiNet
        if (!g_wake_word_detected) {
            // Stage 1: Wake word detection
            wakenet_state_t wn_state = wakenet->detect(wakenet_model_data, buffer);

            if (wn_state == WAKENET_DETECTED) {
                g_wake_word_detected = true;
                ESP_LOGI(TAG, "Wake word detected! Listening for commands...");
                led_controller_set_mode(LED_MODE_WAKE_ACTIVE);
            }
        } else {
            // Stage 2: Command recognition (MultiNet)
            esp_mn_state_t mn_state = multinet->detect(model_data, buffer);

            if (mn_state == ESP_MN_STATE_DETECTED) {
                esp_mn_results_t *result = multinet->get_results(model_data);
                if (result != NULL && result->num > 0) {
                    int command_id = result->command_id[0];
                    ESP_LOGI(TAG, "Command detected: %d - %s (prob: %.2f)",
                             command_id, result->string, result->prob[0]);

                    switch (command_id) {
                    case SR_CMD_FIGHT_FIGHT_FIGHT:
                        ESP_LOGI(TAG, "Fight,Fight,Fight detected! Playing fight song...");
                        play_washington_state_fight_song();
                        break;
                    case SR_CMD_GO_COOOUGS:
                        ESP_LOGI(TAG, "Go Cougs detected! Playing fight song...");
                        play_wsu_fight_song();
                        break;
                    case SR_CMD_TOM_TUTTLE_FROM_TACOMA_WASHINGTON:
                        ESP_LOGI(TAG, "Tim Tuttle detected!");
                        play_tom_tuttle_song();
                        break;
                    case SR_CMD_PLAY_MUSIC:
                        ESP_LOGI(TAG, "Play Music detected!");
                        player_play_music();
                        break;
                    case SR_CMD_STOP:
                        ESP_LOGI(TAG, "Stop detected!");
                        stop_playing();
                        break;
                    case SR_CMD_PLAY_NEXT_SONG:
                        ESP_LOGI(TAG, "Next Song detected!");
                        player_next_song();
                        break;
                    case SR_CMD_PAUSE:
                        ESP_LOGI(TAG, "Pause detected!");
                        player_pause();
                        break;
                    case SR_CMD_RESUME:
                        ESP_LOGI(TAG, "Resume detected!");
                        player_resume();
                        break;
                    case SR_CMD_INCREASE_VOLUME:
                        ESP_LOGI(TAG, "Increase Volume detected!");
                        increase_volume();
                        break;
                    case SR_CMD_DECREASE_VOLUME:
                        ESP_LOGI(TAG, "Decrease Volume detected!");
                        decrease_volume();
                        break;
                    case SR_CMD_MORE_COWBELL:
                        ESP_LOGI(TAG, "More Cowbell detected! Playing cowbell sound...");
                        player_play("file://sdcard/more_cowbell.mp3");
                        break;
                    case SR_CMD_PLAY_COUNTRY_MUSIC:
                        ESP_LOGI(TAG, "Play Country Music detected! Playing country music...");
                        player_play_directory_shuffle("/sdcard/music/country");
                        break;
                    default:
                        ESP_LOGI(TAG, "Unknown command: %d", command_id);
                        break;
                    }

                    // Reset wake word detection after command is processed
                    g_wake_word_detected = false;
                    // Only return to idle if not already in visualizer mode (audio playing)
                    if (led_controller_get_mode() != LED_MODE_VISUALIZER) {
                        led_controller_set_mode(LED_MODE_IDLE);
                    }
                    ESP_LOGI(TAG, "Command processed. Waiting for wake word again...");
                }
            } else if (mn_state == ESP_MN_STATE_TIMEOUT) {
                // If no command detected within timeout, reset wake word detection
                g_wake_word_detected = false;
                // Only return to idle if not already in visualizer mode (audio playing)
                if (led_controller_get_mode() != LED_MODE_VISUALIZER) {
                    led_controller_set_mode(LED_MODE_IDLE);
                }
                ESP_LOGI(TAG, "Command timeout. Waiting for wake word again...");
            }
        }
    }

    free(buffer);
    free(i2s_buffer);
}

// Public API: Initialize speech recognition system
esp_err_t speech_recognition_init(void)
{
    if (g_speech_started) {
        return ESP_ERR_INVALID_STATE;
    }
    ESP_LOGI(TAG, "Initializing speech recognition...");
    esp_err_t status = ESP_FAIL;
    speech_cleanup();

    // Initialize and get available models from SD card.
    if (get_static_srmodels() == NULL && esp_srmodel_init("/sdcard/model") == NULL) {
        ESP_LOGE(TAG, "Failed to load speech models from SD card");
        goto fail;
    }

    // Initialize WakeNet first
    ESP_LOGI(TAG, "Initializing WakeNet...");
    char *wakenet_model_name = esp_srmodel_filter(get_static_srmodels(), ESP_WN_PREFIX, NULL);
    if (wakenet_model_name == NULL) {
        ESP_LOGE(TAG, "Failed to find WakeNet model");
        goto fail;
    }

    ESP_LOGI(TAG, "Using WakeNet model: %s", wakenet_model_name);

    g_wakenet = esp_wn_handle_from_name(wakenet_model_name);
    if (g_wakenet == NULL) {
        ESP_LOGE(TAG, "Failed to create WakeNet handle");
        goto fail;
    }

    // Create WakeNet model with DET_MODE_90 (normal sensitivity)
    g_wakenet_model_data = g_wakenet->create(wakenet_model_name, DET_MODE_90);
    if (g_wakenet_model_data == NULL) {
        ESP_LOGE(TAG, "Failed to create WakeNet model data");
        goto fail;
    }

    // Display wake word information
    int word_num = g_wakenet->get_word_num(g_wakenet_model_data);
    ESP_LOGI(TAG, "WakeNet initialized with %d wake word(s)", word_num);
    for (int i = 1; i <= word_num; i++) {
        char *word_name = g_wakenet->get_word_name(g_wakenet_model_data, i);
        ESP_LOGI(TAG, "  Wake word %d: %s", i, word_name);
    }

    // Get the multinet interface
    char *model_name = esp_srmodel_filter(get_static_srmodels(), ESP_MN_PREFIX, ESP_MN_ENGLISH);
    if (model_name == NULL) {
        ESP_LOGE(TAG, "Failed to find English multinet model");
        goto fail;
    }

    ESP_LOGI(TAG, "Using MultiNet model: %s", model_name);

    g_multinet = esp_mn_handle_from_name(model_name);
    if (g_multinet == NULL) {
        ESP_LOGE(TAG, "Failed to create multinet handle");
        goto fail;
    }

    // Create the model
    g_model_data = g_multinet->create(model_name, 6000);
    if (g_model_data == NULL) {
        ESP_LOGE(TAG, "Failed to create model data");
        goto fail;
    }

    // Initialize commands
    esp_err_t err = esp_mn_commands_alloc(g_multinet, g_model_data);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to allocate commands: %d", err);
        status = err;
        goto fail;
    }

    // Add commands with phonemes
    for (int i = 0; i < SR_CMD_NUM; i++) {
        err = esp_mn_commands_phoneme_add(sr_commands[i].cmd_id, sr_commands[i].text, sr_commands[i].phoneme);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to add command %d: %s", i, sr_commands[i].text);
            status = err;
            goto fail;
        } else {
            ESP_LOGI(TAG, "Added command: %s -> %s", sr_commands[i].text, sr_commands[i].phoneme);
        }
    }

    // Update the model with commands
    esp_mn_error_t *error = esp_mn_commands_update();
    if (error != NULL) {
        ESP_LOGW(TAG, "Some commands failed to update");
        for (int i = 0; i < error->num; i++) {
            ESP_LOGW(TAG, "  Failed: %s", error->phrases[i]->string);
        }
    }

    if (error != NULL && error->num > 0) {
        goto fail;
    }
    g_audio_chunksize = g_wakenet->get_samp_chunksize(g_wakenet_model_data);
    if (g_audio_chunksize <= 0 ||
        g_audio_chunksize != g_multinet->get_samp_chunksize(g_model_data) ||
        get_i2s_rx_handle() == NULL) {
        ESP_LOGE(TAG, "Incompatible speech chunk sizes or missing I2S input");
        goto fail;
    }
    g_audio_buffer = malloc(g_audio_chunksize * sizeof(int16_t));
    g_i2s_buffer = malloc(g_audio_chunksize * DECIMATION_RATIO * 2 * sizeof(int32_t));
    if (g_audio_buffer == NULL || g_i2s_buffer == NULL) {
        status = ESP_ERR_NO_MEM;
        goto fail;
    }
    ESP_LOGI(TAG, "Speech recognition initialized with %d commands", (int)SR_CMD_NUM);

    // Start speech recognition task
    BaseType_t task_created = xTaskCreate(&sr_handler_task, "sr_handler", 8192, NULL, 5, NULL);
    if (task_created != pdPASS) {
        ESP_LOGE(TAG, "Failed to create speech recognition task");
        goto fail;
    }

    g_speech_started = true;
    return ESP_OK;

fail:
    speech_cleanup();
    return status;
}
