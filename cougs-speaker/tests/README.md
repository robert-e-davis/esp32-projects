Run `python3 tests/run_host_tests.py` from the project root. Requires a host C
compiler with AddressSanitizer and UndefinedBehaviorSanitizer support.

The playback tests execute the production controller against fake FreeRTOS,
codec, and player APIs. They check playlist changes, stopping at a track boundary,
single-clip isolation, copied command paths, pause/resume/next, volume limits,
initialization failures, malformed events, and audio-write failures.

The speech tests check streaming conversion across uneven read boundaries and
full-scale signed stereo samples. The SD-card tests inject a mount failure and
verify that initialization returns an error without dereferencing the card.
These tests do not replace hardware checks for microphone quality, I2C failures,
or SD-card removal.
