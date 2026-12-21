#include <stdio.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "pin_map.h"
#include "screen_driver.h"

void app_main(void)
{
    esp_err_t err;
    gpio_config_t busy_cfg = {
        .pin_bit_mask = 1ULL << eink_busy,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    err = gpio_config(&busy_cfg);
    printf("\nEPD037A02 DIAG v0.3 | one-shot full panel test\n");
    printf("Pins: BUSY=%d CS=%d DC=%d RST=%d SDA=%d CLK=%d\n",
           eink_busy, eink_cs, eink_dc, eink_rst, eink_sda, eink_clk);
    if (err != ESP_OK) {
        printf("GPIO config failed: %s\n", esp_err_to_name(err));
    }
    for (int seconds = 15; seconds > 0 && err == ESP_OK; --seconds) {
        printf("[0/4] Ready in %d s | BUSY=%d\n", seconds, gpio_get_level(eink_busy));
        fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }

    const char *stage = "GPIO";
    if (err == ESP_OK) {
        stage = "RESET/SPI/INIT";
        printf("[1/4] RESET and SPI initialization\n");
        fflush(stdout);
        err = screen_driver_init();
    }
    if (err == ESP_OK) {
        stage = "DATA/REFRESH";
        printf("[2/4] Send six bars, power on and refresh once\n");
        fflush(stdout);
        err = screen_driver_show_bars();
    }
    if (err == ESP_OK) {
        stage = "SLEEP";
        printf("[3/4] Power-down completed, entering panel sleep\n");
        fflush(stdout);
        err = screen_driver_deep_sleep();
    }

    if (err == ESP_OK) {
        printf("[4/4] %s: driver sequence completed. Inspect actual six colors.\n",
               screen_driver_refresh_observed() ? "BUSY_PULSE_OBSERVED" : "WARN_NO_BUSY_PULSE");
    } else {
        printf("[STOP] stage=%s error=%s; no automatic retry.\n",
               stage, esp_err_to_name(err));
    }
    for (unsigned n = 0; ; ++n) {
        printf("EPD037A02 DIAG v0.3 heartbeat=%u result=%s stage=%s BUSY=%d\n",
               n, err == ESP_OK ? (screen_driver_refresh_observed() ? "SEQUENCE_OK" : "WARN_NO_BUSY_PULSE") : esp_err_to_name(err),
               stage, gpio_get_level(eink_busy));
        fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}
