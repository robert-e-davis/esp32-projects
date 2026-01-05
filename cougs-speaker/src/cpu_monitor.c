#include "cpu_monitor.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include "esp_heap_caps.h"
#include <string.h>
#include <stdlib.h>

static const char *TAG = "CPU_MONITOR";

// Monitor task handle
static TaskHandle_t monitor_task_handle = NULL;
static uint32_t monitor_interval = 10000; // Default: 10 seconds

// Statistics buffers
#define STATS_BUFFER_SIZE 2048
static char stats_buffer[STATS_BUFFER_SIZE];

// Monitor task
static void cpu_monitor_task(void *pvParameters)
{
    ESP_LOGI(TAG, "CPU Monitor started (interval: %lu ms)", monitor_interval);

    while (1) {
        cpu_monitor_print_stats();
        vTaskDelay(pdMS_TO_TICKS(monitor_interval));
    }
}

esp_err_t cpu_monitor_init(uint32_t monitor_interval_ms)
{
    if (monitor_task_handle != NULL) {
        ESP_LOGW(TAG, "CPU Monitor already initialized");
        return ESP_ERR_INVALID_STATE;
    }

    if (monitor_interval_ms < 1000) {
        ESP_LOGW(TAG, "Monitor interval too short, using minimum of 1000ms");
        monitor_interval_ms = 1000;
    }

    monitor_interval = monitor_interval_ms;

    // Create the monitor task
    BaseType_t ret = xTaskCreate(
        cpu_monitor_task,
        "cpu_monitor",
        4096,                // Stack size
        NULL,
        1,                   // Low priority
        &monitor_task_handle
    );

    if (ret != pdPASS) {
        ESP_LOGE(TAG, "Failed to create CPU monitor task");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "CPU Monitor initialized successfully");
    return ESP_OK;
}

esp_err_t cpu_monitor_deinit(void)
{
    if (monitor_task_handle == NULL) {
        ESP_LOGW(TAG, "CPU Monitor not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    vTaskDelete(monitor_task_handle);
    monitor_task_handle = NULL;

    ESP_LOGI(TAG, "CPU Monitor stopped");
    return ESP_OK;
}

// Structure to hold task CPU usage data
typedef struct {
    char name[configMAX_TASK_NAME_LEN];
    uint32_t runtime;
    uint32_t percentage;
} task_cpu_info_t;

// Comparison function for qsort - sort alphabetically by task name
static int compare_task_names(const void *a, const void *b)
{
    const task_cpu_info_t *task_a = (const task_cpu_info_t *)a;
    const task_cpu_info_t *task_b = (const task_cpu_info_t *)b;
    return strcmp(task_a->name, task_b->name);
}

esp_err_t cpu_monitor_print_stats(void)
{
#if (configGENERATE_RUN_TIME_STATS == 1)
    UBaseType_t num_tasks = uxTaskGetNumberOfTasks();
    TaskStatus_t *task_status_array = pvPortMalloc(num_tasks * sizeof(TaskStatus_t));
    task_cpu_info_t *cpu_info_array = pvPortMalloc(num_tasks * sizeof(task_cpu_info_t));

    if (task_status_array == NULL || cpu_info_array == NULL) {
        ESP_LOGE(TAG, "Failed to allocate memory for task arrays");
        if (task_status_array) vPortFree(task_status_array);
        if (cpu_info_array) vPortFree(cpu_info_array);
        return ESP_ERR_NO_MEM;
    }

    // Get task runtime stats
    uint32_t total_runtime = 0;
    num_tasks = uxTaskGetSystemState(task_status_array, num_tasks, &total_runtime);

    // Calculate the sum of all task runtimes to get true total
    // This handles dual-core systems correctly
    uint64_t actual_total_runtime = 0;
    for (UBaseType_t i = 0; i < num_tasks; i++) {
        actual_total_runtime += task_status_array[i].ulRunTimeCounter;
    }

    // Calculate percentages and store in cpu_info_array
    for (UBaseType_t i = 0; i < num_tasks; i++) {
        strncpy(cpu_info_array[i].name, task_status_array[i].pcTaskName, configMAX_TASK_NAME_LEN - 1);
        cpu_info_array[i].name[configMAX_TASK_NAME_LEN - 1] = '\0';
        cpu_info_array[i].runtime = task_status_array[i].ulRunTimeCounter;

        // Calculate percentage: (task_runtime * 100) / total_runtime
        // On dual-core: sum of all percentages should be ~200% (100% per core)
        if (actual_total_runtime > 0) {
            cpu_info_array[i].percentage = (task_status_array[i].ulRunTimeCounter * 100ULL) / actual_total_runtime;
        } else {
            cpu_info_array[i].percentage = 0;
        }
    }

    // Sort by task name alphabetically
    qsort(cpu_info_array, num_tasks, sizeof(task_cpu_info_t), compare_task_names);

    // Print header
    ESP_LOGI(TAG, "CPU Usage by Task (sorted alphabetically):");
    ESP_LOGI(TAG, "Task Name         Runtime (us)  CPU %%");
    ESP_LOGI(TAG, "----------------------------------------");

    // Print each task with right-justified numbers
    for (UBaseType_t i = 0; i < num_tasks; i++) {
        ESP_LOGI(TAG, "%-16s %12lu  %3lu%%",
                 cpu_info_array[i].name,
                 cpu_info_array[i].runtime,
                 cpu_info_array[i].percentage);
    }

    ESP_LOGI(TAG, "----------------------------------------");

    vPortFree(task_status_array);
    vPortFree(cpu_info_array);

    return ESP_OK;
#else
    ESP_LOGW(TAG, "CPU usage stats not available (CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS not enabled)");
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

uint32_t cpu_monitor_get_task_cpu_usage(const char *task_name)
{
#if (configGENERATE_RUN_TIME_STATS == 1)
    if (task_name == NULL) {
        return 0;
    }

    // Get runtime stats
    vTaskGetRunTimeStats(stats_buffer);

    // Parse the buffer to find the task
    char *line = strtok(stats_buffer, "\n");
    while (line != NULL) {
        if (strstr(line, task_name) != NULL) {
            // Extract percentage from the line
            char *percent_str = strrchr(line, '\t');
            if (percent_str != NULL) {
                // Parse the percentage value (remove the % sign)
                uint32_t percent = 0;
                if (sscanf(percent_str + 1, "%lu", &percent) == 1) {
                    return percent;
                }
            }
        }
        line = strtok(NULL, "\n");
    }
#endif
    return 0;
}

uint32_t cpu_monitor_get_task_stack_watermark(const char *task_name)
{
    if (task_name == NULL) {
        return 0;
    }

    TaskHandle_t task_handle = xTaskGetHandle(task_name);
    if (task_handle == NULL) {
        return 0;
    }

    UBaseType_t watermark = uxTaskGetStackHighWaterMark(task_handle);
    return watermark * sizeof(StackType_t);
}
