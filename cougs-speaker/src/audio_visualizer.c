#include "audio_visualizer.h"
#include "board_led.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_dsp.h"
#include <math.h>
#include <string.h>

static const char *TAG = "VISUALIZER";

// LED colors
#define COLOR_CRIMSON   0xA60F2D
#define COLOR_GRAY      0x4D4D4D
#define COLOR_GREEN     0x00FF00

// FFT Configuration
#define FFT_SIZE        512
#define SAMPLE_RATE     48000  // Must match audio system sample rate
#define NUM_BANDS       LED_STRIP_LED_COUNT  // 7 bands for 7 LEDs
#define AUDIO_QUEUE_LENGTH 2  // Reduced to save heap memory (~2KB instead of 4KB)
#define SAMPLE_SKIP_RATE 2  // Only process every 2nd audio chunk (was 4)

// Command types for the visualizer queue
typedef enum {
    CMD_MODE_CHANGE,
    CMD_AUDIO_DATA
} visualizer_cmd_type_t;

// Unified command structure using union
typedef struct {
    visualizer_cmd_type_t type;
    union {
        led_mode_t mode;
        struct {
            int16_t samples[FFT_SIZE];
            size_t count;
        } audio;
    } data;
} visualizer_cmd_t;

// Audio visualizer state
static led_mode_t current_mode = LED_MODE_IDLE;
static QueueHandle_t visualizer_queue = NULL;

// Static buffer for queue storage (avoids heap fragmentation)
static StaticQueue_t queue_struct;
static uint8_t queue_storage[AUDIO_QUEUE_LENGTH * sizeof(visualizer_cmd_t)] __attribute__((aligned(4)));

// FFT buffers (used only by visualizer task)
// Note: dsps_fft2r_fc32 operates on complex data in-place, needs FFT_SIZE*2 floats
static float fft_input[FFT_SIZE * 2];  // Complex format: [real0, imag0, real1, imag1, ...]
static float fft_output[FFT_SIZE];
static float fft_window[FFT_SIZE];
static int sample_buffer_index = 0;
static int sample_skip_counter = 0;

// Frequency band boundaries (in Hz) for 7 LEDs
// Adjusted for 16kHz sample rate (max freq = 8kHz)
static const int band_freq_low[NUM_BANDS] = {
    20,    // LED 0: Sub-bass
    47,    // LED 1: Bass
    110,   // LED 2: Low-mid
    260,   // LED 3: Mid
    611,   // LED 4: High-mid
    1436,  // LED 5: Presence
    3377   // LED 6: Brilliance
};

static const int band_freq_high[NUM_BANDS] = {
    47,    // LED 0
    110,   // LED 1
    260,   // LED 2
    611,   // LED 3
    1436,  // LED 4
    3377,  // LED 5
    8000   // LED 6
};

// Band magnitudes (smoothed)
static float band_magnitudes[NUM_BANDS] = {0};
static const float SMOOTHING_FACTOR = 0.3f;  // Lower = faster response (was 0.7)

// Idle animation state
static int idle_led_index = 0;
static int idle_colors[LED_STRIP_LED_COUNT];

// Wake pulse animation state
static uint32_t wake_pulse_brightness = 0;
static bool wake_pulse_direction = true;  // true = getting brighter

// Forward declarations
static void visualizer_task(void *pvParameters);
static void update_idle_leds(void);
static void update_wake_pulse_leds(void);
static void update_visualizer_leds(void);
static void init_fft_window(void);
static int freq_to_bin(int freq);
static void process_fft_chunk(const int16_t *samples, size_t sample_count);

esp_err_t audio_visualizer_init(void)
{
    ESP_LOGI(TAG, "Initializing audio visualizer...");
    ESP_LOGI(TAG, "Free heap: %lu bytes", esp_get_free_heap_size());

    // Create queue using static storage to avoid heap fragmentation
    // Each item is ~1KB, using heap was causing corruption
    visualizer_queue = xQueueCreateStatic(
        AUDIO_QUEUE_LENGTH,
        sizeof(visualizer_cmd_t),
        queue_storage,
        &queue_struct
    );
    if (visualizer_queue == NULL) {
        ESP_LOGE(TAG, "Failed to create visualizer queue");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "Queue created with static storage (%lu bytes)", sizeof(queue_storage));

    // Initialize idle animation colors
    for (int i = 0; i < LED_STRIP_LED_COUNT; i++) {
        idle_colors[i] = COLOR_CRIMSON;
    }

    // Initialize FFT window (Hann window)
    init_fft_window();

    // Initialize ESP-DSP
    esp_err_t ret = dsps_fft2r_init_fc32(NULL, FFT_SIZE);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize FFT: %d", ret);
        return ret;
    }

    // Create unified visualizer task with larger stack
    BaseType_t task_created = xTaskCreate(
        visualizer_task,
        "visualizer",
        12288,  // Increased stack size (12KB) to prevent overflow with FFT + cmd buffer
        NULL,
        4,  // Same priority as other user tasks
        NULL
    );

    if (task_created != pdPASS) {
        ESP_LOGE(TAG, "Failed to create visualizer task");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Audio visualizer initialized");
    return ESP_OK;
}

void led_controller_set_mode(led_mode_t mode)
{
    // Check if queue is initialized
    if (visualizer_queue == NULL) {
        ESP_LOGW(TAG, "Visualizer not initialized yet, ignoring mode change");
        return;
    }

    // Send mode change command to queue (non-blocking)
    visualizer_cmd_t cmd = {
        .type = CMD_MODE_CHANGE,
        .data.mode = mode
    };
    if (xQueueSend(visualizer_queue, &cmd, 0) != pdTRUE) {
        ESP_LOGW(TAG, "Visualizer queue full, mode change dropped");
    }
}

led_mode_t led_controller_get_mode(void)
{
    // Direct read - atomic on 32-bit ESP32
    return current_mode;
}

void audio_visualizer_process_samples(const int16_t *samples, size_t sample_count)
{
    // Only process if in visualizer mode
    if (current_mode != LED_MODE_VISUALIZER) {
        return;
    }

    // Skip samples to reduce processing load
    sample_skip_counter++;
    if (sample_skip_counter < SAMPLE_SKIP_RATE) {
        return;
    }
    sample_skip_counter = 0;

    // Don't block the audio callback - just enqueue if space available
    if (visualizer_queue == NULL) {
        return;
    }

    // Prepare audio data command
    visualizer_cmd_t cmd = {
        .type = CMD_AUDIO_DATA,
        .data.audio.count = (sample_count > FFT_SIZE) ? FFT_SIZE : sample_count
    };
    memcpy(cmd.data.audio.samples, samples, cmd.data.audio.count * sizeof(int16_t));

    // Try to send to queue without blocking (0 tick timeout)
    if (xQueueSend(visualizer_queue, &cmd, 0) != pdTRUE) {
        // Queue full - drop this chunk (audio callback can't afford to wait)
        static uint32_t drop_count = 0;
        if (++drop_count % 100 == 0) {
            ESP_LOGW(TAG, "Visualizer queue full, dropped %lu chunks", drop_count);
        }
    }
}

// Process FFT on a chunk of audio samples
static void process_fft_chunk(const int16_t *samples, size_t sample_count)
{
    // Fill FFT input buffer
    // Note: dsps_fft2r_fc32 requires input as [real0, imag0, real1, imag1, ...]
    // For real-only input, we set imaginary parts to 0
    for (size_t i = 0; i < sample_count && sample_buffer_index < FFT_SIZE; i++) {
        // Convert int16 to float and apply window
        fft_input[sample_buffer_index * 2] = (float)samples[i] * fft_window[sample_buffer_index];
        fft_input[sample_buffer_index * 2 + 1] = 0.0f;  // Imaginary part = 0
        sample_buffer_index++;
    }

    // Process FFT when buffer is full
    if (sample_buffer_index >= FFT_SIZE) {
        sample_buffer_index = 0;

        // Perform FFT
        esp_err_t ret = dsps_fft2r_fc32(fft_input, FFT_SIZE);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "FFT failed: %d", ret);
            return;
        }
        dsps_bit_rev_fc32(fft_input, FFT_SIZE);
        dsps_cplx2reC_fc32(fft_input, FFT_SIZE);

        // Calculate magnitude spectrum
        for (int i = 0; i < FFT_SIZE / 2; i++) {
            float real = fft_input[i * 2];
            float imag = fft_input[i * 2 + 1];
            fft_output[i] = sqrtf(real * real + imag * imag);
        }

        // Calculate magnitude for each frequency band (no mutex needed - single task)
        for (int band = 0; band < NUM_BANDS; band++) {
            int bin_low = freq_to_bin(band_freq_low[band]);
            int bin_high = freq_to_bin(band_freq_high[band]);

            float band_sum = 0.0f;
            int bin_count = 0;

            for (int bin = bin_low; bin <= bin_high && bin < FFT_SIZE / 2; bin++) {
                band_sum += fft_output[bin];
                bin_count++;
            }

            float band_avg = (bin_count > 0) ? (band_sum / bin_count) : 0.0f;

            // Apply smoothing
            band_magnitudes[band] = SMOOTHING_FACTOR * band_magnitudes[band] +
                                    (1.0f - SMOOTHING_FACTOR) * band_avg;
        }
    }
}

// Unified visualizer task - handles both FFT processing and LED updates
static void visualizer_task(void *pvParameters)
{
    (void)pvParameters;
    static visualizer_cmd_t cmd;  // Static to avoid stack overflow (1KB+ structure)
    static uint32_t loop_count = 0;

    ESP_LOGI(TAG, "Visualizer task started");
    ESP_LOGI(TAG, "Task stack size: %u bytes", uxTaskGetStackHighWaterMark(NULL) * sizeof(StackType_t));

    while (1) {
        // Periodically log stack usage to detect stack issues
        if (++loop_count % 1000 == 0) {
            UBaseType_t stack_remaining = uxTaskGetStackHighWaterMark(NULL);
            ESP_LOGI(TAG, "Stack high water mark: %u bytes free, heap: %lu bytes",
                     stack_remaining * sizeof(StackType_t), esp_get_free_heap_size());
        }

        // Process commands from queue with timeout based on current mode
        TickType_t timeout = pdMS_TO_TICKS(current_mode == LED_MODE_VISUALIZER ? 50 :
                                          current_mode == LED_MODE_WAKE_ACTIVE ? 20 : 100);

        bool cmd_received = xQueueReceive(visualizer_queue, &cmd, timeout) == pdTRUE;

        if (cmd_received) {
            if (cmd.type == CMD_MODE_CHANGE) {
                // Handle mode change
                if (current_mode != cmd.data.mode) {
                    ESP_LOGI(TAG, "LED mode changed: %d -> %d", current_mode, cmd.data.mode);
                    current_mode = cmd.data.mode;

                    // Reset state when changing modes
                    if (cmd.data.mode == LED_MODE_WAKE_ACTIVE) {
                        wake_pulse_brightness = 0;
                        wake_pulse_direction = true;
                    } else if (cmd.data.mode == LED_MODE_VISUALIZER) {
                        // Clear band magnitudes (no mutex needed - single task)
                        memset(band_magnitudes, 0, sizeof(band_magnitudes));
                        sample_buffer_index = 0;
                    }
                }
            } else if (cmd.type == CMD_AUDIO_DATA) {
                // Process audio data for FFT
                if (current_mode == LED_MODE_VISUALIZER) {
                    process_fft_chunk(cmd.data.audio.samples, cmd.data.audio.count);
                }
                // Skip LED update this iteration - continue processing queue
                continue;
            }
        }

        // Update LEDs only when NOT processing audio data (to avoid conflicts)
        switch (current_mode) {
            case LED_MODE_IDLE:
                update_idle_leds();
                break;

            case LED_MODE_WAKE_ACTIVE:
                update_wake_pulse_leds();
                break;

            case LED_MODE_VISUALIZER:
                update_visualizer_leds();
                break;
        }
    }
}

static void update_idle_leds(void)
{
    // Rotating crimson/gray pattern (original behavior)
    for (int i = 0; i < LED_STRIP_LED_COUNT; i++) {
        board_led_set_hex_brightness(i, idle_colors[i], 5);
    }
    board_led_strip_refresh();

    // Toggle current LED color
    idle_colors[idle_led_index] = (idle_colors[idle_led_index] == COLOR_CRIMSON) ?
                                   COLOR_GRAY : COLOR_CRIMSON;
    idle_led_index = (idle_led_index + 1) % LED_STRIP_LED_COUNT;
}

static void update_wake_pulse_leds(void)
{
    // Pulsing green effect
    if (wake_pulse_direction) {
        wake_pulse_brightness += 5;
        if (wake_pulse_brightness >= 50) {
            wake_pulse_brightness = 50;
            wake_pulse_direction = false;
        }
    } else {
        wake_pulse_brightness -= 5;
        if (wake_pulse_brightness <= 10) {
            wake_pulse_brightness = 10;
            wake_pulse_direction = true;
        }
    }

    // Set all LEDs to pulsing green
    for (int i = 0; i < LED_STRIP_LED_COUNT; i++) {
        board_led_set_hex_brightness(i, COLOR_GREEN, wake_pulse_brightness);
    }
    board_led_strip_refresh();
}

static void update_visualizer_leds(void)
{
    // Rainbow colors for each frequency band
    static const uint32_t band_colors[NUM_BANDS] = {
        0xFF0000,  // Red - Sub-bass
        0xFF4500,  // Orange-red - Bass
        0xFFFF00,  // Yellow - Low-mid
        0x00FF00,  // Green - Mid
        0x00FFFF,  // Cyan - High-mid
        0x0000FF,  // Blue - Presence
        0x8B00FF   // Violet - Brilliance
    };

    // Logarithmic scaling parameters for better dynamic range
    const float MIN_MAGNITUDE = 5000.0f;     // Minimum magnitude to register (raised threshold)
    const float MAX_MAGNITUDE = 2000000.0f;  // Maximum expected magnitude (10x higher!)
    const uint8_t MIN_BRIGHTNESS = 1;        // Minimum brightness (very dim for contrast)
    const uint8_t MAX_BRIGHTNESS = 100;      // Maximum brightness

    // Debug: Log magnitudes occasionally for monitoring
    static uint32_t debug_count = 0;
    static uint8_t last_brightness[NUM_BANDS] = {0};
    bool should_log = (++debug_count % 500 == 0);  // Log every 500 iterations instead of 100

    if (should_log) {
        ESP_LOGI(TAG, "FFT magnitudes: [%.0f, %.0f, %.0f, %.0f, %.0f, %.0f, %.0f]",
                 band_magnitudes[0], band_magnitudes[1], band_magnitudes[2],
                 band_magnitudes[3], band_magnitudes[4], band_magnitudes[5],
                 band_magnitudes[6]);
    }

    // Map magnitudes to LED brightness using logarithmic scaling
    for (int i = 0; i < NUM_BANDS; i++) {
        // Validate band magnitude to prevent issues
        if (!isfinite(band_magnitudes[i]) || band_magnitudes[i] < 0) {
            band_magnitudes[i] = 0;
        }

        uint8_t brightness;
        if (band_magnitudes[i] < MIN_MAGNITUDE) {
            // Below threshold - use minimum brightness
            brightness = MIN_BRIGHTNESS;
        } else {
            // Logarithmic scaling: log10(magnitude / MIN) / log10(MAX / MIN)
            float normalized = log10f(band_magnitudes[i] / MIN_MAGNITUDE) /
                              log10f(MAX_MAGNITUDE / MIN_MAGNITUDE);
            normalized = fminf(fmaxf(normalized, 0.0f), 1.0f);  // Clamp to [0, 1]

            // Apply gamma correction for perceptual linearity (gamma = 2.2)
            // This makes brightness changes appear more linear to human eyes
            float gamma_corrected = powf(normalized, 1.0f / 2.2f);

            // Map to brightness range
            brightness = (uint8_t)(MIN_BRIGHTNESS + gamma_corrected * (MAX_BRIGHTNESS - MIN_BRIGHTNESS));
        }

        last_brightness[i] = brightness;

        esp_err_t ret = board_led_set_hex_brightness(i, band_colors[i], brightness);
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "Failed to set LED %d brightness", i);
            return;  // Stop if LED operation fails
        }
    }

    // Log brightness values and detect changes
    if (should_log) {
        // Calculate how much brightness changed
        int total_change = 0;
        static uint8_t prev_brightness[NUM_BANDS] = {0};
        for (int i = 0; i < NUM_BANDS; i++) {
            total_change += abs(last_brightness[i] - prev_brightness[i]);
            prev_brightness[i] = last_brightness[i];
        }

        ESP_LOGI(TAG, "LED brightness: [%d, %d, %d, %d, %d, %d, %d] (change: %d)",
                 last_brightness[0], last_brightness[1], last_brightness[2],
                 last_brightness[3], last_brightness[4], last_brightness[5],
                 last_brightness[6], total_change);
    }

    board_led_strip_refresh();
}

static void init_fft_window(void)
{
    // Hann window function
    for (int i = 0; i < FFT_SIZE; i++) {
        fft_window[i] = 0.5f * (1.0f - cosf(2.0f * M_PI * i / (FFT_SIZE - 1)));
    }
}

static int freq_to_bin(int freq)
{
    // Convert frequency in Hz to FFT bin index
    return (int)((float)freq * FFT_SIZE / SAMPLE_RATE);
}
