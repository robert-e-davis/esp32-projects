#pragma once

#include "esp_err.h"
#include <stdbool.h>

// LED display modes
typedef enum {
    LED_MODE_IDLE,           // Rotating crimson/gray pattern
    LED_MODE_WAKE_ACTIVE,    // Pulsing green (wake word detected)
    LED_MODE_VISUALIZER      // FFT-based frequency visualization
} led_mode_t;

// Initialize the audio visualizer and LED controller
esp_err_t audio_visualizer_init(void);

// Set the LED display mode
void led_controller_set_mode(led_mode_t mode);

// Get the current LED display mode (for checking if audio is playing)
led_mode_t led_controller_get_mode(void);

// Process audio samples for FFT visualization (call from audio callback)
void audio_visualizer_process_samples(const int16_t *samples, size_t sample_count);
