#include "../src/speech_decimator.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>

int main(void)
{
    speech_decimator_t state = {0};
    int16_t sample = 123;
    assert(!speech_decimator_push(&state, INT32_MAX, INT32_MAX, &sample));
    assert(!speech_decimator_push(&state, INT32_MAX, INT32_MAX, &sample));
    assert(speech_decimator_push(&state, INT32_MAX, INT32_MAX, &sample));
    assert(sample == INT16_MAX);
    for (int i = 0; i < 3; ++i) speech_decimator_push(&state, INT32_MIN, INT32_MIN, &sample);
    assert(sample == INT16_MIN);
    // Arbitrary read boundaries must preserve all frames, producing precisely
    // 512 output samples for each 1536 input stereo frames.
    size_t input = 0, output = 0;
    const unsigned reads[] = {1, 7, 512, 3, 255, 17, 1024};
    while (input < 15360) {
        unsigned count = reads[input % (sizeof(reads) / sizeof(reads[0]))];
        while (count-- && input < 15360) {
            if (speech_decimator_push(&state, 120 * 65536, -60 * 65536, &sample)) {
                assert(sample == 30);
                output++;
            }
            input++;
        }
    }
    assert(output == 5120 && state.frames == 0);
    puts("Speech conversion regression tests passed");
}
