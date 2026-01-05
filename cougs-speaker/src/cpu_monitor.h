#ifndef CPU_MONITOR_H
#define CPU_MONITOR_H

#include "esp_err.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize the CPU monitor
 *
 * Creates a monitoring task that periodically logs:
 * - CPU usage per task
 * - Task states, priorities, and stack usage
 * - Heap memory statistics
 *
 * @param monitor_interval_ms Interval between monitoring reports in milliseconds
 * @return esp_err_t ESP_OK on success
 */
esp_err_t cpu_monitor_init(uint32_t monitor_interval_ms);

/**
 * @brief Stop and cleanup the CPU monitor
 *
 * @return esp_err_t ESP_OK on success
 */
esp_err_t cpu_monitor_deinit(void);

/**
 * @brief Print current CPU usage statistics immediately
 *
 * @return esp_err_t ESP_OK on success
 */
esp_err_t cpu_monitor_print_stats(void);

/**
 * @brief Get CPU usage for a specific task
 *
 * @param task_name Name of the task to query
 * @return uint32_t CPU usage percentage (0-100), or 0 if task not found
 */
uint32_t cpu_monitor_get_task_cpu_usage(const char *task_name);

/**
 * @brief Get stack high watermark for a specific task
 *
 * @param task_name Name of the task to query
 * @return uint32_t Stack high watermark in bytes (minimum free stack), or 0 if task not found
 */
uint32_t cpu_monitor_get_task_stack_watermark(const char *task_name);

#ifdef __cplusplus
}
#endif

#endif // CPU_MONITOR_H
