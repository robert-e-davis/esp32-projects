#include "host_platform.h"
#define GPIO_NUM_40 40
#define GPIO_NUM_42 42
#define GPIO_NUM_41 41
#define GPIO_NUM_NC -1
#define SDMMC_SLOT_FLAG_INTERNAL_PULLUP 1
#define SDMMC_HOST_DEFAULT() ((sdmmc_host_t){0})
#define SDMMC_SLOT_CONFIG_DEFAULT() ((sdmmc_slot_config_t){0})
typedef struct { bool format_if_mount_failed; int max_files, allocation_unit_size; } esp_vfs_fat_mount_config_t;
typedef struct { int dummy; } sdmmc_card_t;
typedef struct { int dummy; } sdmmc_host_t;
typedef struct { int width, clk, cmd, d0, d1, d2, d3, cd, flags; } sdmmc_slot_config_t;
static int mount_result, print_count;
static sdmmc_card_t fake_card;
static int esp_vfs_fat_sdmmc_mount(const char *path, sdmmc_host_t *host,
                                 sdmmc_slot_config_t *slot, esp_vfs_fat_mount_config_t *cfg,
                                 sdmmc_card_t **card) {
    assert(!cfg->format_if_mount_failed);
    *card = mount_result == ESP_OK ? &fake_card : NULL;
    return mount_result;
}
static void sdmmc_card_print_info(FILE *out, const sdmmc_card_t *card) {
    assert(card == &fake_card); print_count++;
}
#include "../src/board/board_sdcard.c"
int main(void) {
    mount_result = ESP_FAIL;
    assert(board_sdcard_init() == ESP_FAIL && print_count == 0);
    mount_result = ESP_OK;
    assert(board_sdcard_init() == ESP_OK && print_count == 1);
    puts("SD-card mount failure regression tests passed");
}
