// Exercise the actual playback controller with fake FreeRTOS and player APIs.
#include "../src/audio_player.c"

static esp_asp_state_t fake_state;
static char last_url[512];
static int run_count, fake_volume = 60;
static int fail_create, fail_callback, fail_stop, fail_output;
static int (*event_callback)(esp_asp_event_pkt_t *, void *);

esp_codec_dev_handle_t get_player_device_handle(void) { return (void *)1; }
int esp_codec_dev_get_out_vol(void *p, int *v) { *v = fake_volume; return 0; }
int esp_codec_dev_set_out_vol(void *p, int v) { fake_volume = v; return 0; }
int esp_codec_dev_write(void *p, void *data, int size) { return fail_output ? -1 : 0; }
void board_io_expander_set_pin_level(int pin, uint8_t level) {}
void audio_visualizer_process_samples(const int16_t *samples, size_t count) {}
void led_controller_set_mode(led_mode_t mode) {}
int esp_audio_simple_player_new(esp_asp_cfg_t *cfg, esp_asp_handle_t *p) {
    if (fail_create) return ESP_ERR_NO_MEM;
    *p = (void *)1; return 0;
}
int esp_audio_simple_player_set_event(esp_asp_handle_t p, int (*cb)(esp_asp_event_pkt_t *, void *), void *ctx) {
    event_callback = cb; return fail_callback ? ESP_FAIL : ESP_OK;
}
int esp_audio_simple_player_destroy(esp_asp_handle_t p) { return 0; }
int esp_audio_simple_player_stop(esp_asp_handle_t p) {
    if (fail_stop) return ESP_FAIL;
    fake_state = ESP_ASP_STATE_STOPPED; return 0;
}
int esp_audio_simple_player_run(esp_asp_handle_t p, const char *url, void *info) {
    snprintf(last_url, sizeof(last_url), "%s", url);
    run_count++; fake_state = ESP_ASP_STATE_RUNNING; return 0;
}
int esp_audio_simple_player_pause(esp_asp_handle_t p) { fake_state = ESP_ASP_STATE_PAUSED; return 0; }
int esp_audio_simple_player_resume(esp_asp_handle_t p) { fake_state = ESP_ASP_STATE_RUNNING; return 0; }
int esp_audio_simple_player_get_state(esp_asp_handle_t p, esp_asp_state_t *s) { *s = fake_state; return 0; }
const char *esp_audio_simple_player_state_to_str(esp_asp_state_t s) { return "fake state"; }
static void drain_commands(void) {
    worker_idle = false;
    if (setjmp(worker_exit) == 0) player_control_task(NULL);
}
static void make_playlist(const char *directory) {
    player_play_directory(directory); drain_commands();
    assert(playlist_active && playlist.count == 2);
}
int main(void) {
    fail_create = 1;
    assert(audio_player_init() != ESP_OK && command_queue == NULL);
    fail_create = 0; fail_callback = 1;
    assert(audio_player_init() != ESP_OK && command_queue == NULL && player_handle == NULL);
    fail_callback = 0;
    assert(audio_player_init() == ESP_OK);
    assert(audio_player_init() == ESP_ERR_INVALID_STATE);

    char directory[] = "/tmp/cougs-playlist-XXXXXX";
    assert(mkdtemp(directory));
    char paths[2][512];
    for (int i = 0; i < 2; ++i) {
        snprintf(paths[i], sizeof(paths[i]), "%s/%d.mp3", directory, i);
        FILE *f = fopen(paths[i], "w"); assert(f); fclose(f);
    }
    make_playlist(directory);
    // A natural finish advances exactly once; a later user stop must stay stopped.
    int before = run_count;
    fake_state = ESP_ASP_STATE_FINISHED; drain_commands();
    assert(run_count == before + 1);
    fake_state = ESP_ASP_STATE_FINISHED; player_stop(); drain_commands();
    assert(run_count == before + 1 && !playlist_active && fake_state == ESP_ASP_STATE_STOPPED);
    drain_commands(); assert(run_count == before + 1);

    // A one-off sound discards the old playlist and does not resume it on finish.
    make_playlist(directory); before = run_count;
    player_play("file:///sdcard/fight.mp3"); drain_commands();
    assert(!playlist_active && playlist.count == 0 && run_count == before + 1);
    fake_state = ESP_ASP_STATE_FINISHED; drain_commands();
    assert(run_count == before + 1);

    // Replacing a playlist owns its memory independently of the caller's buffer.
    make_playlist(directory);
    char copied_path[512]; snprintf(copied_path, sizeof(copied_path), "%s", directory);
    player_play_directory_shuffle(copied_path); memset(copied_path, 'x', strlen(copied_path));
    drain_commands(); assert(playlist_active && playlist.count == 2);
    player_pause(); drain_commands(); assert(fake_state == ESP_ASP_STATE_PAUSED);
    player_resume(); drain_commands(); assert(fake_state == ESP_ASP_STATE_RUNNING);
    before = run_count; player_next_song(); drain_commands(); assert(run_count == before + 1);

    // A failed stop must not free a playlist still used by the player.
    fail_stop = 1; player_play("file:///sdcard/other.mp3"); drain_commands();
    assert(playlist.count == 2); fail_stop = 0;
    player_stop(); drain_commands();
    for (int i = 0; i < 20; ++i) { increase_volume(); drain_commands(); }
    assert(fake_volume == 100);
    for (int i = 0; i < 20; ++i) { decrease_volume(); drain_commands(); }
    assert(fake_volume == 0);

    // Reject malformed event payloads and propagate audio write failures.
    esp_asp_state_t state = ESP_ASP_STATE_RUNNING;
    esp_asp_event_pkt_t bad = {ESP_ASP_EVENT_TYPE_STATE, &state, sizeof(state) + 100};
    assert(event_callback(&bad, NULL) == -1);
    int16_t samples[] = {INT16_MIN, -1, 0, INT16_MAX};
    assert(out_data_callback((uint8_t *)samples, sizeof(samples), NULL) == 0);
    fail_output = 1;
    assert(out_data_callback((uint8_t *)samples, sizeof(samples), NULL) == -1);
    drain_commands(); assert(!playlist_active);

    playlist_queue_clear(); vQueueDelete(command_queue);
    for (int i = 0; i < 2; ++i) unlink(paths[i]);
    rmdir(directory);
    puts("Playback regression tests passed");
}
