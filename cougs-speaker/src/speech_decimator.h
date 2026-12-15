#pragma once

#include <stdbool.h>
#include <stdint.h>

// Streaming 48 kHz stereo to 16 kHz mono conversion. Preserve state between reads.
typedef struct {
    int64_t sum;
    unsigned frames;
} speech_decimator_t;

static inline bool speech_decimator_push(speech_decimator_t *state,
                                         int32_t left, int32_t right, int16_t *sample)
{
    state->sum += (int64_t)left + right;
    if (++state->frames != 3) {
        return false;
    }
    // Average both channels and three frames without overflowing signed 32-bit audio.
    *sample = (int16_t)(state->sum / (6LL * 65536));
    state->sum = 0;
    state->frames = 0;
    return true;
}
