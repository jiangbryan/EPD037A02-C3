/*
 * Stand-alone ESP32-C3 Wi-Fi diagnostic. No panel driver or panel GPIO
 * configuration. Manual activation only; one attempt per reset.
 */
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include <unistd.h>
#include "esp_err.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "driver/temperature_sensor.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define SSID "EPD-WiFi-Test"
#define PASSWORD "EPDphoto2026"
#define TX_POWER_QUARTER_DBM 20
#define TEST_SECONDS 300
#define TEMP_LIMIT_C 65.0f
#define TEMP_RISE_LIMIT_C 20.0f
static const char *TAG = "wifi_diag";
static temperature_sensor_handle_t tsens;
static bool wifi_initialized;
static bool wifi_started;
static bool attempted;
static float baseline;

static const char *reason_name(esp_reset_reason_t reason) {
    switch (reason) {
        case ESP_RST_POWERON: return "POWERON";
        case ESP_RST_SW: return "SOFTWARE";
        case ESP_RST_PANIC: return "PANIC";
        case ESP_RST_INT_WDT: return "INT_WDT";
        case ESP_RST_TASK_WDT: return "TASK_WDT";
        case ESP_RST_WDT: return "WDT";
        case ESP_RST_BROWNOUT: return "BROWNOUT";
        default: return "OTHER";
    }
}
static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_AP_START) {
        ESP_LOGI(TAG, "EVENT AP_START");
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
        ESP_LOGI(TAG, "EVENT CLIENT_CONNECTED");
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STADISCONNECTED) {
        ESP_LOGI(TAG, "EVENT CLIENT_DISCONNECTED");
    } else if (base == IP_EVENT && id == IP_EVENT_AP_STAIPASSIGNED) {
        ESP_LOGI(TAG, "EVENT CLIENT_IP_ASSIGNED");
    }
}
static bool step(const char *name, esp_err_t e) {
    ESP_LOGI(TAG, "STEP %s -> %s", name, esp_err_to_name(e));
    return e == ESP_OK;
}
static void stop_wifi(const char *why) {
    ESP_LOGW(TAG, "STOP: %s; no automatic restart", why);
    if (wifi_started) {
        esp_err_t e = esp_wifi_stop();
        step("WIFI_STOP", e);
        if (e != ESP_OK) ESP_LOGE(TAG, "STOP failed; disconnect USB power.");
    }
    if (wifi_initialized) {
        esp_err_t e = esp_wifi_deinit();
        step("WIFI_DEINIT", e);
        if (e != ESP_OK) ESP_LOGE(TAG, "DEINIT failed; disconnect USB power.");
    }
    wifi_started = false;
    wifi_initialized = false;
}
static bool prepare_temp(void) {
    temperature_sensor_config_t config = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
    if (!step("TEMP_INSTALL", temperature_sensor_install(&config, &tsens))) return false;
    return step("TEMP_ENABLE", temperature_sensor_enable(tsens));
}
static bool read_temp(float *t) {
    return tsens && temperature_sensor_get_celsius(tsens, t) == ESP_OK;
}
static bool start_ap(void) {
    if (!step("NVS_INIT", nvs_flash_init())) return false;
    if (!step("NETIF_INIT", esp_netif_init())) return false;
    if (!step("EVENT_LOOP", esp_event_loop_create_default())) return false;
    if (!esp_netif_create_default_wifi_ap()) {
        ESP_LOGE(TAG, "STEP AP_NETIF -> failed");
        return false;
    }
    if (!step("AP_EVENTS", esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL))) return false;
    if (!step("IP_EVENTS", esp_event_handler_register(IP_EVENT, IP_EVENT_AP_STAIPASSIGNED, wifi_event, NULL))) return false;
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    if (!step("WIFI_INIT", esp_wifi_init(&cfg))) return false;
    wifi_initialized = true;
    if (!step("RAM_STORAGE", esp_wifi_set_storage(WIFI_STORAGE_RAM))) return false;
    wifi_config_t ap = {
        .ap = {
            .ssid = SSID, .ssid_len = sizeof(SSID)-1, .password = PASSWORD,
            .channel = 6, .max_connection = 1, .authmode = WIFI_AUTH_WPA2_PSK
        }
    };
    if (!step("AP_MODE", esp_wifi_set_mode(WIFI_MODE_AP))) return false;
    if (!step("AP_CONFIG", esp_wifi_set_config(WIFI_IF_AP, &ap))) return false;
    ESP_LOGI(TAG, "Starting RF (PHY limit configured at build time)");
    fflush(stdout);
    if (!step("WIFI_START", esp_wifi_start())) return false;
    wifi_started = true;
    if (!step("LOW_TX_POWER", esp_wifi_set_max_tx_power(TX_POWER_QUARTER_DBM))) return false;
    int8_t power = 0;
    if (!step("VERIFY_TX_POWER", esp_wifi_get_max_tx_power(&power))) return false;
    if (power > TX_POWER_QUARTER_DBM) {
        ESP_LOGE(TAG, "Unexpected TX power setting: %d", (int)power);
        return false;
    }
    ESP_LOGI(TAG, "AP_READY SSID=%s max_tx=%d quarter-dBm (%.2f dBm)", SSID, (int)power, power/4.0);
    return true;
}

void app_main(void) {
    setvbuf(stdin, NULL, _IONBF, 0);
    setvbuf(stdout, NULL, _IONBF, 0);
    esp_reset_reason_t reason = esp_reset_reason();
    printf("\nEPD037A02 C3 v0.4-wifi-test reset=%s(%d)\n", reason_name(reason), (int)reason);
    printf("Radio OFF; panel GPIOs untouched. Bare board ONLY. Press w to start ONE test, q to stop.\n");
    bool temp_ok = prepare_temp();
    TickType_t started = 0, last_report = xTaskGetTickCount();
    unsigned heartbeat = 0;
    for (;;) {
        // Native USB Serial/JTAG default VFS uses nonblocking reads.
        char ch = 0;
        ssize_t n = read(STDIN_FILENO, &ch, 1);
        if (n > 0 && (ch == 'q' || ch == 'Q') && wifi_started) {
            stop_wifi("manual stop");
        }
        if (n > 0 && (ch == 'w' || ch == 'W') && !attempted) {
            attempted = true;
            if (!temp_ok || !read_temp(&baseline) || baseline >= TEMP_LIMIT_C) {
                ESP_LOGE(TAG, "REFUSED: temperature unavailable or too high. Keep board disconnected.");
            } else {
                ESP_LOGI(TAG, "Baseline die temp=%.1f C; initializing Wi-Fi", baseline);
                if (!start_ap()) {
                    stop_wifi("AP initialization failed");
                } else {
                    started = xTaskGetTickCount();
                    ESP_LOGI(TAG, "Test ends automatically after %d seconds", TEST_SECONDS);
                }
            }
        }
        TickType_t now = xTaskGetTickCount();
        if ((TickType_t)(now - last_report) >= pdMS_TO_TICKS(1000)) {
            last_report = now;
            float t = 0;
            bool valid = temp_ok && read_temp(&t);
            unsigned elapsed = wifi_started ? (unsigned)((now-started)/configTICK_RATE_HZ) : 0;
            const char *state = wifi_started ? "AP_ON" : attempted ? "STOPPED" : "WAIT_W";
            printf("DIAG heartbeat=%u state=%s elapsed=%us die_temp=", heartbeat++, state, elapsed);
            if (valid) printf("%.1fC", t); else printf("NA");
            printf(" heap=%lu\n", (unsigned long)esp_get_free_heap_size());
            if (wifi_started && (!valid || t >= TEMP_LIMIT_C || t-baseline >= TEMP_RISE_LIMIT_C))
                stop_wifi("die temperature guard");
            else if (wifi_started && elapsed >= TEST_SECONDS)
                stop_wifi("test duration complete");
        }
        vTaskDelay(pdMS_TO_TICKS(25));
    }
}
