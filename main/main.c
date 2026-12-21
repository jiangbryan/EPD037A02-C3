#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "pin_map.h"
void app_main(void) {
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << eink_busy,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    gpio_config(&cfg);
    unsigned n = 0;
    while (1) {
        printf("EPD037A02 DIAG v0.2 heartbeat=%u BUSY=%d\n", n++, gpio_get_level(eink_busy));
        fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
