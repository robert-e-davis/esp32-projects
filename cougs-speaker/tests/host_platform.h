#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <assert.h>
#include <setjmp.h>
#include <dirent.h>
#include <unistd.h>

typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_CODEC_DEV_OK 0
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGD(...) ((void)0)
static inline const char *esp_err_to_name(int error) { return "fake error"; }
typedef unsigned TickType_t;
typedef int BaseType_t;
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define portTICK_PERIOD_MS 1
#define pdMS_TO_TICKS(ms) (ms)
#define portMAX_DELAY UINT32_MAX
static inline void vTaskDelay(unsigned ticks) {}
static inline int xTaskCreate(void (*task)(void *), const char *name, unsigned stack,
                              void *arg, unsigned priority, void *handle) { return pdPASS; }

typedef struct { size_t size; unsigned count, head; unsigned char *data; } *QueueHandle_t;
static jmp_buf worker_exit;
static bool worker_idle;
static inline QueueHandle_t xQueueCreate(unsigned count, size_t size) {
    QueueHandle_t q = calloc(1, sizeof(*q));
    assert(count == 8);
    q->size = size; q->data = calloc(count, size); return q;
}
static inline int xQueueSend(QueueHandle_t q, const void *item, unsigned timeout) {
    if (q->count == 8) return pdFALSE;
    memcpy(q->data + ((q->head + q->count++) % 8) * q->size, item, q->size);
    return pdTRUE;
}
static inline int xQueueReceive(QueueHandle_t q, void *item, unsigned timeout) {
    if (!q->count) {
        if (worker_idle) longjmp(worker_exit, 1);
        worker_idle = true; return pdFALSE;
    }
    memcpy(item, q->data + q->head * q->size, q->size);
    q->head = (q->head + 1) % 8; q->count--; return pdTRUE;
}
static inline unsigned uxQueueMessagesWaiting(QueueHandle_t q) { return q->count; }
static inline void vQueueDelete(QueueHandle_t q) { free(q->data); free(q); }

static inline int64_t esp_timer_get_time(void) { return 123456; }
typedef void *esp_codec_dev_handle_t;
esp_codec_dev_handle_t get_player_device_handle(void);
int esp_codec_dev_get_out_vol(void *, int *);
int esp_codec_dev_set_out_vol(void *, int);
int esp_codec_dev_write(void *, void *, int);
#define EXTIO_POWER_AMPLIFIER_ENABLE_PIN 256
void board_io_expander_set_pin_level(int pin, uint8_t level);

typedef void *esp_asp_handle_t;
typedef enum { ESP_ASP_STATE_NONE, ESP_ASP_STATE_RUNNING, ESP_ASP_STATE_PAUSED,
               ESP_ASP_STATE_STOPPED, ESP_ASP_STATE_FINISHED, ESP_ASP_STATE_ERROR } esp_asp_state_t;
#define ESP_ASP_EVENT_TYPE_MUSIC_INFO 1
#define ESP_ASP_EVENT_TYPE_STATE 2
typedef struct { int sample_rate, bitrate; uint16_t channels:8, bits:8; } esp_asp_music_info_t;
typedef struct { int type; void *payload; int payload_size; } esp_asp_event_pkt_t;
typedef struct { int (*cb)(uint8_t *, int, void *); void *user_ctx; } esp_asp_func_t;
typedef struct { esp_asp_func_t in, out; } esp_asp_cfg_t;
int esp_audio_simple_player_new(esp_asp_cfg_t *, esp_asp_handle_t *);
int esp_audio_simple_player_set_event(esp_asp_handle_t, int (*)(esp_asp_event_pkt_t *, void *), void *);
int esp_audio_simple_player_destroy(esp_asp_handle_t);
int esp_audio_simple_player_stop(esp_asp_handle_t);
int esp_audio_simple_player_run(esp_asp_handle_t, const char *, void *);
int esp_audio_simple_player_pause(esp_asp_handle_t);
int esp_audio_simple_player_resume(esp_asp_handle_t);
int esp_audio_simple_player_get_state(esp_asp_handle_t, esp_asp_state_t *);
const char *esp_audio_simple_player_state_to_str(esp_asp_state_t);
