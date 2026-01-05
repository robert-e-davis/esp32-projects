#include <sys/unistd.h>
#include <sys/stat.h>
#include "dirent.h"
#include <errno.h>

#include "board.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "driver/i2s_types.h"
#include "driver/gpio.h"
#include "esp_check.h"
#include "led_strip.h"
#include "led_strip_rmt.h"
#include "esp_io_expander_tca95xx_16bit.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "driver/sdmmc_host.h"
#include "sdmmc_cmd.h"
#include "es8311_codec.h"
#include "esp_system.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_vol.h"
#include "esp_codec_dev_defaults.h"
#include "esp_audio_simple_player.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_check.h"

static const char *TAG = "BOARD";

#define I2C_MASTER_SCL_IO   10         
#define I2C_MASTER_SDA_IO   11          
#define I2C_MASTER_NUM      I2C_NUM_0 
#define I2C_ADDRESS         ESP_IO_EXPANDER_I2C_TCA9555_ADDRESS_000


static led_strip_handle_t led_strip_handle = NULL;
static i2c_master_bus_handle_t i2c_handle = NULL;
static esp_io_expander_handle_t io_expander_handle = NULL;
static esp_codec_dev_handle_t player_device_handle = NULL;



void board_led_init(void)
{
    // LED strip general initialization, according to your led board design
    led_strip_config_t strip_config = {
        .strip_gpio_num = LED_STRIP_GPIO_PIN, // The GPIO that connected to the LED strip's data line
        .max_leds = LED_STRIP_LED_COUNT,      // The number of LEDs in the strip,
        .led_model = LED_MODEL_WS2812,        // LED strip model
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_RGB, // The color order of the strip: GRB
        .flags = {
            .invert_out = false, // don't invert the output signal
        }
    };

    // LED strip backend configuration: RMT
    led_strip_rmt_config_t rmt_config = {
        .clk_src = RMT_CLK_SRC_DEFAULT,        // different clock source can lead to different power consumption
        .resolution_hz = LED_STRIP_RMT_RES_HZ, // RMT counter clock frequency
        .mem_block_symbols = LED_STRIP_MEMORY_BLOCK_WORDS, // the memory block size used by the RMT channel
        .flags = {
            .with_dma = LED_STRIP_USE_DMA,     // Using DMA can improve performance when driving more LEDs
        }
    };

    // LED Strip object handle
    ESP_ERROR_CHECK(led_strip_new_rmt_device(&strip_config, &rmt_config, &led_strip_handle));
    ESP_LOGI(TAG, "Created LED strip object with RMT backend");
}

esp_err_t board_led_set_hex(int index, uint32_t hex_color)
{
    // Extract components using bit shifting
    uint8_t r = (hex_color >> 16) & 0xFF; // Top 8 bits
    uint8_t g = (hex_color >> 8)  & 0xFF; // Middle 8 bits
    uint8_t b =  hex_color        & 0xFF; // Bottom 8 bits

    // Pass them to the standard function
    return led_strip_set_pixel(led_strip_handle, index, r, g, b);
}

esp_err_t board_led_set_hex_brightness(int index, uint32_t hex_color, uint8_t brightness_percent)
{
    // 1. Clamp brightness to 0-100 just in case
    if (brightness_percent > 100) brightness_percent = 100;

    // 2. Extract standard RGB components
    uint32_t r = (hex_color >> 16) & 0xFF;
    uint32_t g = (hex_color >> 8)  & 0xFF;
    uint32_t b =  hex_color        & 0xFF;

    // 3. Apply Brightness Scaling
    // Formula: (Color * Percent) / 100
    r = (r * brightness_percent) / 100;
    g = (g * brightness_percent) / 100;
    b = (b * brightness_percent) / 100;

    // 4. Set the pixel
    return led_strip_set_pixel(led_strip_handle, index, r, g, b);
}

esp_err_t board_led_strip_refresh(void)
{
    return led_strip_refresh(led_strip_handle);
}

static void i2c_bus_init(void)
{
    const i2c_master_bus_config_t bus_config = {
        .i2c_port = I2C_MASTER_NUM,
        .sda_io_num = I2C_MASTER_SDA_IO,
        .scl_io_num = I2C_MASTER_SCL_IO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
    };

    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_config, &i2c_handle));
    ESP_LOGI(TAG, "I2C master bus initialized");
}

static void i2c_bus_deinit(void)
{
    ESP_ERROR_CHECK(i2c_del_master_bus(i2c_handle));
    ESP_LOGI(TAG, "I2C master bus deinitialized");
}

static void i2c_dev_tca95xx_16bit_init(void)
{
    ESP_ERROR_CHECK(esp_io_expander_new_i2c_tca95xx_16bit(i2c_handle, I2C_ADDRESS, &io_expander_handle));

    ESP_ERROR_CHECK(esp_io_expander_set_dir(io_expander_handle, 
        (
            IO_EXPANDER_PIN_NUM_0 | // LCD Reset
            IO_EXPANDER_PIN_NUM_1 | // Touch Panel Reset
            IO_EXPANDER_PIN_NUM_5 | // Camera Power Down
            IO_EXPANDER_PIN_NUM_6 | // Camera Select
            IO_EXPANDER_PIN_NUM_8   // Audio Amplifier Enable
        ), IO_EXPANDER_OUTPUT));

    ESP_ERROR_CHECK(esp_io_expander_set_dir(io_expander_handle, 
        (   // Note SD_D3 is connected to IO Expander pin 3 but not used as SD_D1, SD_D2 are not connected on this board
            IO_EXPANDER_PIN_NUM_2  | // Touch Panel Interrupt
            IO_EXPANDER_PIN_NUM_9  | // Button 1
            IO_EXPANDER_PIN_NUM_10 | // Button 2
            IO_EXPANDER_PIN_NUM_11   // Button 3
        ), IO_EXPANDER_INPUT));

    ESP_LOGI(TAG, "TCA9555 device initialized");
}

static void i2c_dev_tca95xx_16bit_deinit(void)
{
    ESP_ERROR_CHECK(esp_io_expander_del(io_expander_handle));
    ESP_LOGI(TAG, "TCA9555 device deinitialized");
}


typedef struct {
    esp_io_expander_pin_num_t pin_num;
    bool is_pressed;
    bool last_pressed;
    uint64_t press_start;
    button_callback_t long_press_callback;
    button_callback_t short_press_callback;
} button_state_t;

#define BUTTON_COUNT 3
static const uint32_t LONG_PRESS_MS = 1000;

static button_state_t button_states[BUTTON_COUNT] = { 
    {IO_EXPANDER_PIN_NUM_9, false, false, 0, NULL, NULL}, 
    {IO_EXPANDER_PIN_NUM_10, false, false, 0, NULL, NULL}, 
    {IO_EXPANDER_PIN_NUM_11, false, false, 0, NULL, NULL} 
};


static void scan_buttons_task(void *arg) 
{
     while(1)
    {
        uint32_t mask;
        ESP_RETURN_VOID_ON_ERROR(esp_io_expander_get_level(io_expander_handle, IO_EXPANDER_PIN_NUM_9 | IO_EXPANDER_PIN_NUM_10 | IO_EXPANDER_PIN_NUM_11, &mask), TAG, "failed to read IO expander");

        for (int i = 0; i < BUTTON_COUNT; i++) {
            uint64_t now = esp_timer_get_time() / 1000; 

            button_state_t *button = &button_states[i];

            button->is_pressed = !(mask & button->pin_num);
            
            // check for pressed transition
            if (button->is_pressed && !button->last_pressed) {
                button->press_start = now;
            }
            // check for released transition 
            else if (!button->is_pressed && button->last_pressed) {
                
                uint32_t press_time = now - button->press_start;
                if (press_time > LONG_PRESS_MS) {
                    ESP_LOGI(TAG, "long press detected");
                    if (button->long_press_callback) {
                        button->long_press_callback();
                    }
                } else {
                    ESP_LOGI(TAG, "short press detected");
                    if (button->short_press_callback) {
                        button->short_press_callback();
                    }
                }
            }

            button->last_pressed = button->is_pressed;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

static void button_init(void) 
{
    xTaskCreatePinnedToCore(scan_buttons_task, "Button Scan",4096, NULL, 3, NULL, tskNO_AFFINITY);
}

void button_register_callback(button_id_t id, button_event_t type, button_callback_t callback) {
    if (id < 0 || id >= BUTTON_COUNT) {
        ESP_LOGW(TAG, "Invalid button ID: %d", id);
        return;
    }

    button_state_t *button = &button_states[id];
    if (type == BUTTON_EVENT_SHORT_PRESS) {
        button->short_press_callback = callback;
    } else if (type == BUTTON_EVENT_LONG_PRESS) {
        button->long_press_callback = callback;
    } else {
        ESP_LOGW(TAG, "Invalid button event type: %d", type);
    }
}

#define MOUNT_POINT "/sdcard"
#define SDMMC_BUS_WIDTH 1
#define GPIO_SDMMC_CLK   GPIO_NUM_40
#define GPIO_SDMMC_CMD   GPIO_NUM_42
#define GPIO_SDMMC_D0    GPIO_NUM_41
#define GPIO_SDMMC_D1    GPIO_NUM_NC
#define GPIO_SDMMC_D2    GPIO_NUM_NC
#define GPIO_SDMMC_D3    GPIO_NUM_NC
#define GPIO_SDMMC_DET   GPIO_NUM_NC


void mount_sd_card(void)
{
    esp_vfs_fat_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 10,
        .allocation_unit_size = 16 * 1024
    };

    sdmmc_card_t *card = NULL;
    const char mount_point[] = MOUNT_POINT;
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    sdmmc_slot_config_t slot_config = SDMMC_SLOT_CONFIG_DEFAULT();
    slot_config.width = SDMMC_BUS_WIDTH;
    slot_config.clk = GPIO_SDMMC_CLK;
    slot_config.cmd = GPIO_SDMMC_CMD;
    slot_config.d0 = GPIO_SDMMC_D0;
    slot_config.d1 = GPIO_SDMMC_D1;
    slot_config.d2 = GPIO_SDMMC_D2;
    slot_config.d3 = GPIO_SDMMC_D3;
    slot_config.cd = GPIO_SDMMC_DET;
    slot_config.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    esp_vfs_fat_sdmmc_mount(mount_point, &host, &slot_config, &mount_config, &card);
    sdmmc_card_print_info(stdout, card);

    // SD card mounting code would go here
    ESP_LOGI(TAG, "SD card mounted");
}

void list_sd_files(void)
{
    // Code to list files on the SD card would go here
    ESP_LOGI(TAG, "Listing files on SD card...");

    DIR *dir = opendir(MOUNT_POINT);
    if (dir == NULL) {
        ESP_LOGE(TAG, "Failed to open directory");
        return;
    }

    // 2. Iterate over directory entries
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        
        // entry->d_type helps distinguish files from folders
        const char *type_str = (entry->d_type == DT_DIR) ? "DIR " : "FILE";

        // entry->d_name is the filename
        ESP_LOGI(TAG, "  [%s] %s", type_str, entry->d_name);
    }

    // 3. Close the directory
    closedir(dir);
}

#define I2S_NUM I2S_NUM_1
#define SAMPLE_RATE     16000
#define BITS_PER_SAMPLE I2S_DATA_BIT_WIDTH_32BIT
static i2s_chan_handle_t rx_handle = NULL;
static i2s_chan_handle_t tx_handle = NULL;
#define GPIO_I2S_MCLK     (GPIO_NUM_12)
#define GPIO_I2S_SCLK     (GPIO_NUM_13)
#define GPIO_I2S_LRCK     (GPIO_NUM_14)
#define GPIO_I2S_ASDOUT   (GPIO_NUM_15)
#define GPIO_I2S_DSDIN    (GPIO_NUM_16)
#define GPIO_PA_CTRL      (GPIO_NUM_NC)
#define VOLUME            60 

void i2s_init(void)
{
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true; // Auto clear the legacy data in the DMA buffer
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, &tx_handle, &rx_handle));

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(BITS_PER_SAMPLE, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = GPIO_I2S_MCLK,
            .bclk = GPIO_I2S_SCLK,
            .ws   = GPIO_I2S_LRCK,
            .dout = GPIO_I2S_DSDIN,
            .din  = GPIO_I2S_ASDOUT,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };

    ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx_handle, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx_handle, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(tx_handle));
    ESP_ERROR_CHECK(i2s_channel_enable(rx_handle));

    ESP_LOGI(TAG, "I2S initialized");

}

esp_err_t es8311_codec_init(void)
{
    ESP_LOGI(TAG, "Initializing Audio Codecs via esp_codec_dev...");

    /* Create control interface with I2C bus handle */
    audio_codec_i2c_cfg_t i2c_cfg = {
        .addr = ES8311_CODEC_DEFAULT_ADDR,
        .bus_handle = i2c_handle
    };
    const audio_codec_ctrl_if_t *ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    assert(ctrl_if);

    /* Create data interface with I2S bus handle */
    audio_codec_i2s_cfg_t i2s_cfg = {
        .port = I2S_NUM,
        .rx_handle = NULL,
        .tx_handle = tx_handle,
    };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);
    assert(data_if);

    /* Create ES8311 interface handle */
    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();
    assert(gpio_if);

    es8311_codec_cfg_t es8311_cfg = {
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
        .ctrl_if = ctrl_if,
        .gpio_if = gpio_if,
        .pa_pin = GPIO_PA_CTRL,
        .use_mclk = false,
    };
    const audio_codec_if_t *es8311_if = es8311_codec_new(&es8311_cfg);
    assert(es8311_if);


    /* Create the top codec handle with ES8311 interface handle and data interface */
    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
        .codec_if = es8311_if,
        .data_if = data_if,
    };
    player_device_handle = esp_codec_dev_new(&dev_cfg);
    assert(player_device_handle);


    /* Specify the sample configurations and open the device */
    esp_codec_dev_sample_info_t sample_cfg = {
        .bits_per_sample = BITS_PER_SAMPLE,
        .channel = 2,
        .channel_mask = 0x03,
        .sample_rate = SAMPLE_RATE,
    };
    if (esp_codec_dev_open(player_device_handle, &sample_cfg) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "Open codec device failed");
        return ESP_FAIL;
    }

    /* Set the initial volume and gain */
    if (esp_codec_dev_set_out_vol(player_device_handle, VOLUME) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "set output volume failed");
        return ESP_FAIL;
    }
    return ESP_OK;
}

#define ES7210_MIC_SELECTED (ES7210_SEL_MIC1 | ES7210_SEL_MIC2 | ES7210_SEL_MIC3 | ES7210_SEL_MIC4)
#define RECORD_VOLUME  30

esp_err_t es7210_codec_init(void)
{
    ESP_LOGI(TAG, "Initializing Audio Codecs via esp_codec_dev...");

    // incoming data interface
    audio_codec_i2s_cfg_t i2s_cfg = {
        .port = I2S_NUM_1,
        .rx_handle = rx_handle,
        .tx_handle = NULL,
    };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);
    assert(data_if);


    // record control interface
    audio_codec_i2c_cfg_t i2c_cfg = {
        .addr = ES7210_CODEC_DEFAULT_ADDR,
        .bus_handle = i2c_handle
    };
    const audio_codec_ctrl_if_t *ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    assert(ctrl_if);

    /* Create ES7210 interface handle */
    es7210_codec_cfg_t es7210_cfg = {
        .ctrl_if = ctrl_if,
        .mic_selected = ES7210_MIC_SELECTED,
    };
    const audio_codec_if_t *es7210_if = es7210_codec_new(&es7210_cfg);
    assert(es7210_if);
   
    /* Create the top codec handle with ES7210 interface handle and data interface */
    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_IN,
        .codec_if = es7210_if,
        .data_if = data_if,
    };
    esp_codec_dev_handle_t codec_handle = esp_codec_dev_new(&dev_cfg);
    assert(codec_handle);

    
    esp_codec_dev_sample_info_t fs = {
        .sample_rate = SAMPLE_RATE,
        .channel = 2,
        .bits_per_sample = BITS_PER_SAMPLE,
    };
    esp_codec_dev_open(codec_handle, &fs);


    if (esp_codec_dev_set_in_gain(codec_handle, RECORD_VOLUME) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "set input gain failed");
        assert(false);
    }
    
    // esp_codec_dev_set_in_gain(codec_handle, RECORD_VOLUME);
    //esp_codec_dev_set_in_channel_gain(codec_handle, ESP_CODEC_DEV_MAKE_CHANNEL_MASK(0), RECORD_VOLUME);
    //esp_codec_dev_set_in_channel_gain(codec_handle, ESP_CODEC_DEV_MAKE_CHANNEL_MASK(1), RECORD_VOLUME);
    //esp_codec_dev_set_in_channel_gain(codec_handle, ESP_CODEC_DEV_MAKE_CHANNEL_MASK(2), RECORD_VOLUME);
    //esp_codec_dev_set_in_channel_gain(codec_handle, ESP_CODEC_DEV_MAKE_CHANNEL_MASK(3), RECORD_VOLUME);
    
    return ESP_OK;
}

static esp_asp_handle_t player_handle = NULL;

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
        /*if(st == ESP_ASP_STATE_FINISHED)
        {

        }*/
    }
    return 0;
}

static int s_play_sample_rate = 16000;
static int s_play_channel_format = 2;
static int s_bits_per_chan = 16;

esp_err_t esp_audio_play(const int16_t* data, int length, uint32_t ticks_to_wait)
{
    size_t bytes_write = 0;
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
    esp_audio_play((int16_t*)data,data_size, 500 / portTICK_PERIOD_MS);
    return 0;
}

esp_err_t audio_player_init() {

    esp_asp_cfg_t cfg = {
        .in.cb = NULL,
        .in.user_ctx = NULL,
        .out.cb = out_data_callback,
        .out.user_ctx = NULL,
    };

    esp_gmf_err_t err = esp_audio_simple_player_new(&cfg, &player_handle);
    err = esp_audio_simple_player_set_event(player_handle, mock_event_callback, NULL);


    ESP_LOGI(TAG, "Audio player initialized");
    return ESP_OK;
}


void board_init(void) {
    board_led_init();
    i2c_bus_init();
    i2c_dev_tca95xx_16bit_init();
    button_init();
    mount_sd_card();
    i2s_init(); // audio interface
    es8311_codec_init(); // audio output
    es7210_codec_init(); // audio input
    audio_player_init();

    ESP_LOGI(TAG, "Board initialized");
}

void enable_audio_amplifier(void)
{
    ESP_ERROR_CHECK(esp_io_expander_set_level(io_expander_handle, IO_EXPANDER_PIN_NUM_8, 1));
    vTaskDelay(pdMS_TO_TICKS(10));
    ESP_LOGI(TAG, "Audio amplifier enabled");
}

void disable_audio_amplifier(void)
{
    ESP_ERROR_CHECK(esp_io_expander_set_level(io_expander_handle, IO_EXPANDER_PIN_NUM_8, 0));
    vTaskDelay(pdMS_TO_TICKS(10));
    ESP_LOGI(TAG, "Audio amplifier disabled");
}

void player_play(const char* url) {
    esp_audio_simple_player_stop(player_handle);
    ESP_ERROR_CHECK(esp_audio_simple_player_run(player_handle, url, NULL));
    enable_audio_amplifier();
    ESP_LOGI(TAG, "Playing URL: %s", url);
}

void player_resume(void){
    ESP_ERROR_CHECK(esp_audio_simple_player_resume(player_handle));
    enable_audio_amplifier();
    ESP_LOGI(TAG, "Resumed playback");  
}

void player_pause(void){
    ESP_ERROR_CHECK(esp_audio_simple_player_pause(player_handle));
    disable_audio_amplifier();
    ESP_LOGI(TAG, "Paused playback");
}

void player_stop(void){
    ESP_ERROR_CHECK(esp_audio_simple_player_stop(player_handle));
    disable_audio_amplifier();
    ESP_LOGI(TAG, "Stopped playback");
}
