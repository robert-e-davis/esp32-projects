#include "board_led.h"
#include "led_strip.h"
#include "led_strip_rmt.h"
#include "esp_log.h"
#include "esp_err.h"

static const char *TAG = "BOARD_LED";

#define LED_STRIP_GPIO_PIN GPIO_NUM_38

// No DMA and 10MHz resolution, 1 tick = 0.1us (led strip needs a high resolution)
#define LED_STRIP_MEMORY_BLOCK_WORDS 0
#define LED_STRIP_USE_DMA 0
#define LED_STRIP_RMT_RES_HZ  (10 * 1000 * 1000)

static led_strip_handle_t led_strip_handle = NULL;

/**
 * @brief Initialize the LED strip
 * 
 * This function sets up the LED strip with the specified configuration,
 * including GPIO pin, number of LEDs, model, color format, and RMT settings.
 */
void board_led_init(void) {
   // LED strip general initialization, according to your led board design
    led_strip_config_t strip_config = {
        .strip_gpio_num = LED_STRIP_GPIO_PIN, // The GPIO that connected to the LED strip's data line
        .max_leds = LED_STRIP_LED_COUNT,      // The number of LEDs in the strip,
        .led_model = LED_MODEL_WS2812,        // LED strip model
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_RGB,
        .flags = {
            .invert_out = false,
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
    ESP_LOGI(TAG, "Created LED strip object");
}

/**
 * @brief Set the color of an LED in the strip using a hex color value and brightness percentage.
 *
 * This function sets the color of the LED at the specified index to the given
 * hex color value, adjusted for the specified brightness percentage.
 *
 * @param index The index of the LED in the strip (0-based).
 * @param hex_color The hex color value in the format 0xRRGGBB.
 * @param brightness_percent The brightness percentage (0-100).
 * @return esp_err_t ESP_OK on success, or an error code on failure.
 */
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
    if (led_strip_handle == NULL) {
        ESP_LOGW(TAG, "LED strip not initialized");
        return ESP_ERR_INVALID_STATE;
    }
    return led_strip_set_pixel(led_strip_handle, index, r, g, b);
}

/**
 * @brief Set the color of an LED in the strip using a hex color value.
 *
 * This function sets the color of the LED at the specified index to the given
 * hex color value with full brightness (100%).
 *
 * @param index The index of the LED in the strip (0-based).
 * @param hex_color The hex color value in the format 0xRRGGBB.
 * @return esp_err_t ESP_OK on success, or an error code on failure.
 */
esp_err_t board_led_set_hex(int index, uint32_t hex_color)
{
    return board_led_set_hex_brightness(index, hex_color, 100);
}

/**
 * @brief Refresh the LED strip to apply any changes made to the LED colors.
 *
 * This function sends the updated color data to the LED strip, causing it
 * to refresh and display the new colors.
 *
 * @return esp_err_t ESP_OK on success, or an error code on failure.
 */
esp_err_t board_led_strip_refresh(void)
{
    if (led_strip_handle == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    return led_strip_refresh(led_strip_handle);
}