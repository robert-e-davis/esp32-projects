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

static const char *TAG = "SPEECH";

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
static volatile bool g_wake_word_detected = false;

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

    if (model_data == NULL) {
        ESP_LOGE(TAG, "Model data is NULL!");
        vTaskDelete(NULL);
        return;
    }

    if (multinet == NULL) {
        ESP_LOGE(TAG, "MultiNet interface is NULL!");
        vTaskDelete(NULL);
        return;
    }

    if (wakenet_model_data == NULL) {
        ESP_LOGE(TAG, "WakeNet model data is NULL!");
        vTaskDelete(NULL);
        return;
    }

    if (wakenet == NULL) {
        ESP_LOGE(TAG, "WakeNet interface is NULL!");
        vTaskDelete(NULL);
        return;
    }

    int audio_chunksize = wakenet->get_samp_chunksize(wakenet_model_data);
    ESP_LOGI(TAG, "Audio chunksize: %d samples", audio_chunksize);

    // Allocate buffer for 16-bit mono audio
    int16_t *buffer = malloc(audio_chunksize * sizeof(int16_t));
    if (buffer == NULL) {
        ESP_LOGE(TAG, "Failed to allocate audio buffer");
        vTaskDelete(NULL);
        return;
    }

    // I2S provides 32-bit stereo data, we need to convert to 16-bit mono
    int32_t *i2s_buffer = malloc(audio_chunksize * 2 * sizeof(int32_t));
    if (i2s_buffer == NULL) {
        ESP_LOGE(TAG, "Failed to allocate I2S buffer");
        free(buffer);
        vTaskDelete(NULL);
        return;
    }

    i2s_chan_handle_t rx_handle = get_i2s_rx_handle();
    if (rx_handle == NULL) {
        ESP_LOGE(TAG, "Failed to get I2S RX handle");
        free(buffer);
        free(i2s_buffer);
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Speech recognition task started with wake word detection");

    while (true) {
        // Read audio from I2S (32-bit stereo at 16kHz)
        size_t bytes_read = 0;
        size_t bytes_to_read = audio_chunksize * 2 * sizeof(int32_t);
        esp_err_t ret = i2s_channel_read(rx_handle, i2s_buffer, bytes_to_read, &bytes_read, portMAX_DELAY);

        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "I2S read failed: %d", ret);
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        // Convert from 32-bit stereo to 16-bit mono (average left/right channels)
        for (int i = 0; i < audio_chunksize; i++) {
            int32_t left = i2s_buffer[i * 2];
            int32_t right = i2s_buffer[i * 2 + 1];
            int32_t avg = (left + right) / 2;
            buffer[i] = (int16_t)(avg >> 16);
        }

        // Two-stage detection: WakeNet first, then MultiNet
        if (!g_wake_word_detected) {
            // Stage 1: Wake word detection
            wakenet_state_t wn_state = wakenet->detect(wakenet_model_data, buffer);

            if (wn_state == WAKENET_DETECTED) {
                g_wake_word_detected = true;
                ESP_LOGI(TAG, "Wake word 'Attention' detected! Listening for commands...");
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
    ESP_LOGI(TAG, "Initializing speech recognition...");

    // Initialize and get available models from SD card
    esp_srmodel_init("/sdcard/model");

    // Initialize WakeNet first
    ESP_LOGI(TAG, "Initializing WakeNet...");
    char *wakenet_model_name = esp_srmodel_filter(get_static_srmodels(), ESP_WN_PREFIX, NULL);
    if (wakenet_model_name == NULL) {
        ESP_LOGE(TAG, "Failed to find WakeNet model");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Using WakeNet model: %s", wakenet_model_name);

    g_wakenet = esp_wn_handle_from_name(wakenet_model_name);
    if (g_wakenet == NULL) {
        ESP_LOGE(TAG, "Failed to create WakeNet handle");
        return ESP_FAIL;
    }

    // Create WakeNet model with DET_MODE_90 (normal sensitivity)
    g_wakenet_model_data = g_wakenet->create(wakenet_model_name, DET_MODE_90);
    if (g_wakenet_model_data == NULL) {
        ESP_LOGE(TAG, "Failed to create WakeNet model data");
        return ESP_FAIL;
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
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Using MultiNet model: %s", model_name);

    g_multinet = esp_mn_handle_from_name(model_name);
    if (g_multinet == NULL) {
        ESP_LOGE(TAG, "Failed to create multinet handle");
        return ESP_FAIL;
    }

    // Create the model
    g_model_data = g_multinet->create(model_name, 6000);
    if (g_model_data == NULL) {
        ESP_LOGE(TAG, "Failed to create model data");
        return ESP_FAIL;
    }

    // Initialize commands
    esp_err_t err = esp_mn_commands_alloc(g_multinet, g_model_data);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to allocate commands: %d", err);
        return err;
    }

    // Add commands with phonemes
    for (int i = 0; i < SR_CMD_NUM; i++) {
        err = esp_mn_commands_phoneme_add(sr_commands[i].cmd_id, sr_commands[i].text, sr_commands[i].phoneme);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Failed to add command %d: %s", i, sr_commands[i].text);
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

    ESP_LOGI(TAG, "Speech recognition initialized with %d commands", SR_CMD_NUM);

    // Start speech recognition task
    BaseType_t task_created = xTaskCreate(&sr_handler_task, "sr_handler", 8192, NULL, 5, NULL);
    if (task_created != pdPASS) {
        ESP_LOGE(TAG, "Failed to create speech recognition task");
        return ESP_FAIL;
    }

    return ESP_OK;
}
