#include "board_sdcard.h"

#include <stdio.h>
#include <dirent.h>
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdmmc_host.h"
#include "driver/gpio.h"

#include "esp_log.h"
#include "esp_err.h"

#define MOUNT_POINT "/sdcard"
#define SDMMC_BUS_WIDTH 1
#define GPIO_SDMMC_CLK   GPIO_NUM_40
#define GPIO_SDMMC_CMD   GPIO_NUM_42
#define GPIO_SDMMC_D0    GPIO_NUM_41
#define GPIO_SDMMC_D1    GPIO_NUM_NC
#define GPIO_SDMMC_D2    GPIO_NUM_NC
#define GPIO_SDMMC_D3    GPIO_NUM_NC
#define GPIO_SDMMC_DET   GPIO_NUM_NC

static const char *TAG = "BOARD_SDCARD";

esp_err_t board_sdcard_init(void)
{
   esp_vfs_fat_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 10,
        .allocation_unit_size = 16 * 1024
    };

    sdmmc_card_t *card = NULL;
    const char mount_point[] = MOUNT_POINT;
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    sdmmc_slot_config_t slot_config = SDMMC_SLOT_CONFIG_DEFAULT();
    slot_config.width = SDMMC_BUS_WIDTH;
    slot_config.clk = GPIO_SDMMC_CLK;
    slot_config.cmd = GPIO_SDMMC_CMD;
    slot_config.d0 = GPIO_SDMMC_D0;
    slot_config.d1 = GPIO_SDMMC_D1;
    slot_config.d2 = GPIO_SDMMC_D2;
    slot_config.d3 = GPIO_SDMMC_D3;
    slot_config.cd = GPIO_SDMMC_DET;
    slot_config.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    esp_err_t ret = esp_vfs_fat_sdmmc_mount(mount_point, &host, &slot_config, &mount_config, &card);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Cannot mount SD card: %s", esp_err_to_name(ret));
        return ret;
    }
    sdmmc_card_print_info(stdout, card);

    // SD card mounting code would go here
    ESP_LOGI(TAG, "SD card mounted");
    return ESP_OK;
}

void list_sd_files(void)
{
    // Code to list files on the SD card would go here
    ESP_LOGI(TAG, "Listing files on SD card...");

    DIR *dir = opendir(MOUNT_POINT);
    if (dir == NULL) {
        ESP_LOGE(TAG, "Failed to open directory");
        return;
    }

    // 2. Iterate over directory entries
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        
        // entry->d_type helps distinguish files from folders
        const char *type_str = (entry->d_type == DT_DIR) ? "DIR " : "FILE";

        // entry->d_name is the filename
        ESP_LOGI(TAG, "  [%s] %s", type_str, entry->d_name);
    }

    // 3. Close the directory
    closedir(dir);
}
