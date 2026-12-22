#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <unistd.h>
#include "driver/temperature_sensor.h"
#include "esp_system.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_http_server.h"
#include "esp_partition.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "screen_driver.h"

#define AP_SSID "EPD-Photo"
#define AP_PASSWORD "EPDphoto2026"
#define UPLOAD_CHUNK 4096
#define IMAGE_SUBTYPE 0x40
static const char *TAG = "photo";
static const esp_partition_t *image_partition;
static uint8_t upload_buf[UPLOAD_CHUNK]; // HTTP server alone accesses this buffer.
static portMUX_TYPE state_lock = portMUX_INITIALIZER_UNLOCKED;
typedef enum { READY, RECEIVING, REFRESHING, DONE, WARNING, FAILED, UPLOAD_ERROR, STAGED } photo_state_t;
static photo_state_t state = READY;
static const char *detail = "ready";
static TickType_t last_activity;
static void touch_activity(void) {
    TickType_t now = xTaskGetTickCount();
    portENTER_CRITICAL(&state_lock);
    last_activity = now;
    portEXIT_CRITICAL(&state_lock);
}
static TickType_t activity_at(void) {
    portENTER_CRITICAL(&state_lock);
    TickType_t t = last_activity;
    portEXIT_CRITICAL(&state_lock);
    return t;
}
extern const unsigned char index_html_start[] asm("_binary_index_html_start");

static void set_state(photo_state_t next, const char *why) {
    portENTER_CRITICAL(&state_lock);
    state = next;
    detail = why;
    portEXIT_CRITICAL(&state_lock);
}
static photo_state_t get_state(void) {
    portENTER_CRITICAL(&state_lock);
    photo_state_t s = state;
    portEXIT_CRITICAL(&state_lock);
    return s;
}
static bool reserve_upload(void) {
    portENTER_CRITICAL(&state_lock);
    bool ok = state == READY || state == UPLOAD_ERROR || state == DONE || state == WARNING;
    if (ok) {
        state = RECEIVING;
        detail = "receiving";
    }
    portEXIT_CRITICAL(&state_lock);
    return ok;
}
static esp_err_t frame_reader(void *ctx, size_t off, uint8_t *buf, size_t len) {
    return esp_partition_read((const esp_partition_t *)ctx, off, buf, len);
}
static void refresh_task(void *unused) {
    (void)unused;
    ESP_LOGI(TAG, "v0.7: RF stopped; waking panel for uploaded image");
    const char *stage = "RESET/INIT";
    esp_err_t err = screen_driver_init();
    if (err == ESP_OK) {
        stage = "DATA/REFRESH";
        err = screen_driver_show_image(frame_reader, (void *)image_partition);
    }
    if (err == ESP_OK) {
        stage = "SLEEP";
        err = screen_driver_deep_sleep();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "STOP: %s: %s (no automatic retry; reboot after checking wiring)", stage, esp_err_to_name(err));
        set_state(FAILED, stage);
    } else if (!screen_driver_refresh_observed()) {
        ESP_LOGW(TAG, "Sequence finished, but BUSY pulse was not observed; inspect screen.");
        set_state(WARNING, "WARN_NO_BUSY_PULSE");
    } else {
        ESP_LOGI(TAG, "Image refresh completed and panel is asleep");
        set_state(DONE, "BUSY_PULSE_OBSERVED");
    }
    vTaskDelete(NULL);
}
static bool valid_color(unsigned n) {
    return n == 0 || n == 1 || n == 2 || n == 3 || n == 5 || n == 6;
}
static esp_err_t text_response(httpd_req_t *req, const char *status, const char *msg) {
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    return httpd_resp_sendstr(req, msg);
}
static esp_err_t root_handler(httpd_req_t *req) {
    touch_activity();
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, (const char *)index_html_start, HTTPD_RESP_USE_STRLEN);
}
static esp_err_t status_handler(httpd_req_t *req) {
    static const char *names[] = {"ready","receiving","refreshing","done","warning","failed","upload_error","staged"};
    portENTER_CRITICAL(&state_lock);
    photo_state_t s = state;
    const char *d = detail;
    portEXIT_CRITICAL(&state_lock);
    char json[160];
    snprintf(json, sizeof(json), "{\"state\":\"%s\",\"detail\":\"%s\",\"version\":\"0.7\"}", names[s], d);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, json);
}
static esp_err_t activity_handler(httpd_req_t *req) {
    touch_activity();
    return text_response(req, "200 OK", "ok");
}
static esp_err_t upload_handler(httpd_req_t *req) {
    if (req->content_len != SCREEN_FRAME_BYTES)
        return text_response(req, "400 Bad Request", "Expected exactly 172800 packed bytes.");
    // Reject form submissions from unrelated webpages; no cross-origin upload API.
    char content_type[64];
    if (httpd_req_get_hdr_value_str(req, "Content-Type", content_type, sizeof(content_type)) != ESP_OK ||
        strcmp(content_type, "application/octet-stream") != 0)
        return text_response(req, "415 Unsupported Media Type", "Expected application/octet-stream.");
    if (!reserve_upload())
        return text_response(req, "409 Conflict", "Panel is busy or needs a reboot after an error.");
    touch_activity();
    const size_t erased = (SCREEN_FRAME_BYTES + 4095U) & ~4095U;
    esp_err_t err = esp_partition_erase_range(image_partition, 0, erased);
    if (err != ESP_OK) {
        set_state(UPLOAD_ERROR, "erase_failed");
        return text_response(req, "500 Internal Server Error", "Image storage erase failed.");
    }
    size_t total = 0;
    int timeouts = 0;
    TickType_t start = xTaskGetTickCount();
    while (total < SCREEN_FRAME_BYTES) {
        if (xTaskGetTickCount() - start > pdMS_TO_TICKS(30000)) {
            set_state(UPLOAD_ERROR, "receive_timeout");
            return text_response(req, "408 Request Timeout", "Upload timed out.");
        }
        size_t n = SCREEN_FRAME_BYTES - total;
        if (n > sizeof(upload_buf)) n = sizeof(upload_buf);
        int got = httpd_req_recv(req, (char *)upload_buf, n);
        if (got == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= 3) continue;
        if (got <= 0) {
            set_state(UPLOAD_ERROR, "incomplete");
            return ESP_FAIL;
        }
        timeouts = 0;
        for (int i = 0; i < got; ++i) {
            if (!valid_color(upload_buf[i] >> 4) || !valid_color(upload_buf[i] & 15)) {
                set_state(UPLOAD_ERROR, "invalid_pixels");
                return text_response(req, "400 Bad Request", "Invalid E6 pixel code.");
            }
        }
        err = esp_partition_write(image_partition, total, upload_buf, (size_t)got);
        if (err != ESP_OK) {
            set_state(UPLOAD_ERROR, "write_failed");
            return text_response(req, "500 Internal Server Error", "Image storage write failed.");
        }
        total += (size_t)got;
    }
    ESP_LOGI(TAG, "Received and validated %u bytes", (unsigned)total);
    esp_err_t ack = text_response(req, "202 Accepted", "Image stored. Wi-Fi will disconnect before refresh.");
    if (ack == ESP_OK) set_state(STAGED, "received_waiting_rf_off");
    else set_state(UPLOAD_ERROR, "ack_failed");
    return ack;
}

#define AP_LIMIT_MS 1800000
#define REOPEN_COOLDOWN_MS 5000
#define MAX_DIE_C 65.0f
#define MAX_RISE_C 20.0f
static httpd_handle_t server;
static bool wifi_initialized, wifi_started, platform_ready;
static esp_netif_t *ap_netif;
static temperature_sensor_handle_t temp_sensor;
static float baseline;
static bool step(const char *name, esp_err_t e) {
    ESP_LOGI(TAG, "STEP %s -> %s", name, esp_err_to_name(e));
    return e == ESP_OK;
}
static bool temperature_ok(float *out) {
    return temp_sensor && temperature_sensor_get_celsius(temp_sensor, out) == ESP_OK;
}
static bool guard_ok(float t) {
    return t < MAX_DIE_C && (t - baseline) < MAX_RISE_C;
}
static bool stop_network(void) {
    bool ok = true;
    if (server) {
        if (step("HTTP_STOP", httpd_stop(server))) server = NULL;
        else ok = false;
    }
    if (wifi_started) {
        if (step("WIFI_STOP", esp_wifi_stop())) wifi_started = false;
        else ok = false;
    }
    if (wifi_initialized && !wifi_started) {
        if (step("WIFI_DEINIT", esp_wifi_deinit())) wifi_initialized = false;
        else ok = false;
    }
    if (ap_netif && !wifi_initialized && !wifi_started) {
        esp_netif_destroy_default_wifi(ap_netif);
        ap_netif = NULL;
    }
    return ok && !server && !wifi_started && !wifi_initialized && !ap_netif;
}
static bool start_ap(void) {
    if (!platform_ready) {
        if (!step("NVS_INIT", nvs_flash_init())) return false;
        if (!step("NETIF_INIT", esp_netif_init())) return false;
        if (!step("EVENT_LOOP", esp_event_loop_create_default())) return false;
        platform_ready = true;
    }
    ap_netif = esp_netif_create_default_wifi_ap();
    if (!ap_netif) return false;
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    if (!step("WIFI_INIT", esp_wifi_init(&init))) return false;
    wifi_initialized = true;
    if (!step("RAM_STORAGE", esp_wifi_set_storage(WIFI_STORAGE_RAM))) return false;
    if (!step("AP_MODE", esp_wifi_set_mode(WIFI_MODE_AP))) return false;
    wifi_config_t cfg = {
        .ap = {
            .ssid = AP_SSID, .password = AP_PASSWORD, .ssid_len = sizeof(AP_SSID)-1,
            .channel = 6, .max_connection = 1, .authmode = WIFI_AUTH_WPA2_PSK,
        }
    };
    if (!step("AP_CONFIG", esp_wifi_set_config(WIFI_IF_AP, &cfg))) return false;
    if (!step("WIFI_START", esp_wifi_start())) return false;
    wifi_started = true;
    if (!step("LOW_TX_POWER", esp_wifi_set_max_tx_power(20))) return false;
    int8_t power = 0;
    if (!step("VERIFY_TX_POWER", esp_wifi_get_max_tx_power(&power)) || power > 20) return false;
    httpd_config_t http_cfg = HTTPD_DEFAULT_CONFIG();
    http_cfg.stack_size = 8192;
    http_cfg.max_open_sockets = 4;
    http_cfg.lru_purge_enable = true;
    http_cfg.recv_wait_timeout = 5;
    if (!step("HTTP_START", httpd_start(&server, &http_cfg))) return false;
    const httpd_uri_t root = {.uri = "/", .method = HTTP_GET, .handler = root_handler};
    const httpd_uri_t status = {.uri = "/status", .method = HTTP_GET, .handler = status_handler};
    const httpd_uri_t activity = {.uri = "/activity", .method = HTTP_POST, .handler = activity_handler};
    const httpd_uri_t upload = {.uri = "/upload", .method = HTTP_POST, .handler = upload_handler};
    if (!step("HTTP_ROOT", httpd_register_uri_handler(server, &root)) ||
        !step("HTTP_STATUS", httpd_register_uri_handler(server, &status)) ||
        !step("HTTP_ACTIVITY", httpd_register_uri_handler(server, &activity)) ||
        !step("HTTP_UPLOAD", httpd_register_uri_handler(server, &upload))) return false;
    ESP_LOGI(TAG, "AP_READY SSID=%s http://192.168.4.1/ max_tx=%d quarter-dBm; 1800 s idle limit", AP_SSID, (int)power);
    touch_activity();
    return true;
}
void app_main(void) {
    ESP_LOGI(TAG, "EPD037A02 C3 v0.7-photo: radio OFF, panel untouched. Press w to open Wi-Fi; q cancels. RF off during refresh; reopen after guarded cooldown.");
    image_partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, IMAGE_SUBTYPE, "epd_image");
    if (!image_partition || image_partition->size < SCREEN_FRAME_BYTES) {
        ESP_LOGE(TAG, "Image partition missing or too small");
        return;
    }
    temperature_sensor_config_t cfg = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
    if (!step("TEMP_INSTALL", temperature_sensor_install(&cfg, &temp_sensor))) return;
    if (!step("TEMP_ENABLE", temperature_sensor_enable(temp_sensor))) return;
    bool started_session = false, active = false, locked = false;
    bool saw_staged = false, reopen = false, cooling = false, therm_warned = false;
    TickType_t staged_at = 0, closed_at = 0;
    unsigned heartbeat = 0;
    for (;;) {
        float t = 0.0f;
        bool valid = temperature_ok(&t);
        char ch = 0;
        if (read(STDIN_FILENO, &ch, 1) == 1) {
            if ((ch == 'w' || ch == 'W') && !active && !reopen && !locked && get_state() != REFRESHING) {
                if (!started_session) {
                    baseline = t;
                    started_session = true;
                }
                if (!valid || !guard_ok(t)) {
                    locked = true;
                    set_state(FAILED, "temperature_before_wifi");
                } else if (!start_ap()) {
                    stop_network();
                    locked = true;
                    set_state(FAILED, "wifi_start_failed");
                } else {
                    active = true;
                    saw_staged = false;
                    set_state(READY, "ready");
                }
            } else if ((ch == 'q' || ch == 'Q') && (active || reopen)) {
                if (active && !stop_network()) locked = true;
                active = false;
                reopen = false;
                cooling = false;
                if (get_state() != REFRESHING) set_state(locked ? FAILED : READY, locked ? "wifi_stop_failed" : "wifi_cancelled");
            }
        }
        photo_state_t p = get_state();
        if (active) {
            if (!valid || !guard_ok(t)) {
                ESP_LOGW(TAG, "Wi-Fi stopped: temperature guard; restart only after checking hardware.");
                stop_network();
                active = false;
                locked = true;
                set_state(FAILED, "wifi_temperature_guard");
            } else if (p != RECEIVING && p != STAGED &&
                       xTaskGetTickCount() - activity_at() >= pdMS_TO_TICKS(AP_LIMIT_MS)) {
                ESP_LOGI(TAG, "Wi-Fi idle limit reached. Press w to reopen.");
                locked = !stop_network();
                active = false;
                set_state(locked ? FAILED : READY, locked ? "wifi_stop_failed" : "wifi_idle_timeout");
            } else if (p == STAGED) {
                if (!saw_staged) {
                    saw_staged = true;
                    staged_at = xTaskGetTickCount();
                } else if (xTaskGetTickCount() - staged_at >= pdMS_TO_TICKS(2000)) {
                    bool rf_off = stop_network();
                    active = false;
                    vTaskDelay(pdMS_TO_TICKS(2000));
                    valid = temperature_ok(&t);
                    if (!rf_off || !valid || !guard_ok(t)) {
                        locked = true;
                        set_state(FAILED, "rf_off_or_temperature_check");
                    } else {
                        set_state(REFRESHING, "rf_off_refresh");
                        therm_warned = false;
                        cooling = false;
                        reopen = true;
                        if (xTaskCreate(refresh_task, "epd_refresh", 8192, NULL, 5, NULL) != pdPASS) {
                            reopen = false;
                            locked = true;
                            set_state(FAILED, "refresh_task_failed");
                        }
                    }
                }
            }
        }
        p = get_state();
        if (p == REFRESHING && (!valid || !guard_ok(t))) {
            locked = true;
            reopen = false;
            if (!therm_warned) {
                ESP_LOGW(TAG, "Temperature guard during refresh; radio stays off. Unplug if any component is unusually hot.");
                therm_warned = true;
            }
        }
        if (p == FAILED) {
            locked = true;
            reopen = false;
        }
        if (reopen && !locked && (p == DONE || p == WARNING)) {
            if (!cooling) {
                cooling = true;
                closed_at = xTaskGetTickCount();
                ESP_LOGI(TAG, "Refresh sequence finished; cooldown before AP restart.");
            } else if (xTaskGetTickCount() - closed_at >= pdMS_TO_TICKS(REOPEN_COOLDOWN_MS)) {
                reopen = false;
                cooling = false;
                if (!valid || !guard_ok(t)) {
                    locked = true;
                    ESP_LOGW(TAG, "Temperature guard: AP will not reopen.");
                    set_state(FAILED, "temperature_before_reopen");
                } else if (!start_ap()) {
                    stop_network();
                    locked = true;
                    set_state(FAILED, "wifi_restart_failed");
                } else {
                    active = true;
                    saw_staged = false;
                    ESP_LOGI(TAG, "READY_FOR_NEXT_PHOTO (previous result: %s)", p == DONE ? "DONE" : "WARNING");
                }
            }
        }
        p = get_state();
        static const char *states[] = {"READY","RECEIVING","REFRESHING","DONE","WARNING","FAILED","UPLOAD_ERROR","STAGED"};
        ESP_LOGI(TAG, "DIAG heartbeat=%u phase=%s image=%s die_temp=%.1fC valid=%d heap=%lu",
                 heartbeat++, active ? "AP_ON" : locked ? "STOPPED" : reopen ? "RF_OFF_REFRESH" : "WAIT_W",
                 states[p], (double)t, (int)valid, (unsigned long)esp_get_free_heap_size());
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
