#include "esp_log.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "screen_driver.h"

static const char *TAG = "bringup";

void app_main(void)
{
    ESP_LOGI(TAG, "OSPTEK EPD037A02 / JD7601 / ESP32-C3 %dx%d, v0.1",
             SCREEN_WIDTH, SCREEN_HEIGHT);
    ESP_LOGI(TAG, "One color-bar refresh only; panel sleeps afterward.");
    vTaskDelay(pdMS_TO_TICKS(1500));

    esp_err_t err = screen_driver_init();
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Sending six bars: black / white / yellow / red / blue / green");
        err = screen_driver_show_bars();
    }
    if (err == ESP_OK) {
        err = screen_driver_deep_sleep();
    }

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "DONE: inspect six colors. Panel is asleep; USB remains available.");
    } else {
        ESP_LOGE(TAG, "Stopped: %s. Power off, check panel wiring; no automatic retry.",
                 esp_err_to_name(err));
    }
}
