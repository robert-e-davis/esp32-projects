idf_component_register(SRCS "cpu_monitor.c" "audio_visualizer.c" "speech.c" "app.c" "audio_player.c"
                    INCLUDE_DIRS "."
                    REQUIRES board espressif__esp_audio_simple_player espressif__gmf_core espressif__esp-sr espressif__esp-dsp esp_timer)