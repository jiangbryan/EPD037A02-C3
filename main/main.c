#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_log.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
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
typedef enum { READY, RECEIVING, REFRESHING, DONE, WARNING, FAILED, UPLOAD_ERROR } photo_state_t;
static photo_state_t state = READY;
static const char *detail = "ready";
extern const unsigned char index_html_start[] asm("_binary_index_html_start");

static void set_state(photo_state_t next, const char *why) {
    portENTER_CRITICAL(&state_lock);
    state = next;
    detail = why;
    portEXIT_CRITICAL(&state_lock);
}
static bool reserve_upload(void) {
    portENTER_CRITICAL(&state_lock);
    bool ok = state != RECEIVING && state != REFRESHING && state != FAILED;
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
    ESP_LOGI(TAG, "v0.4: waking panel for uploaded image");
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
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, (const char *)index_html_start, HTTPD_RESP_USE_STRLEN);
}
static esp_err_t status_handler(httpd_req_t *req) {
    static const char *names[] = {"ready","receiving","refreshing","done","warning","failed","upload_error"};
    portENTER_CRITICAL(&state_lock);
    photo_state_t s = state;
    const char *d = detail;
    portEXIT_CRITICAL(&state_lock);
    char json[160];
    snprintf(json, sizeof(json), "{\"state\":\"%s\",\"detail\":\"%s\",\"version\":\"0.4\"}", names[s], d);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, json);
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
    set_state(REFRESHING, "refreshing");
    if (xTaskCreate(refresh_task, "epd_refresh", 6144, NULL, 5, NULL) != pdPASS) {
        set_state(UPLOAD_ERROR, "task_failed");
        return text_response(req, "503 Service Unavailable", "Not enough memory to start refresh.");
    }
    return text_response(req, "202 Accepted", "Image accepted; refreshing.");
}
static void start_ap(void) {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(esp_netif_create_default_wifi_ap() ? ESP_OK : ESP_FAIL);
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    wifi_config_t cfg = {
        .ap = {
            .ssid = AP_SSID, .password = AP_PASSWORD, .ssid_len = sizeof(AP_SSID)-1,
            .channel = 6, .max_connection = 3, .authmode = WIFI_AUTH_WPA2_PSK,
        }
    };
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
}
void app_main(void) {
    ESP_LOGI(TAG, "EPD037A02 C3 v0.4 Photo | panel idle until upload");
    image_partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, IMAGE_SUBTYPE, "epd_image");
    ESP_ERROR_CHECK(image_partition && image_partition->size >= SCREEN_FRAME_BYTES ? ESP_OK : ESP_ERR_NOT_FOUND);
    start_ap();
    httpd_handle_t server = NULL;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 6144;
    cfg.max_open_sockets = 4;
    cfg.lru_purge_enable = true;
    cfg.recv_wait_timeout = 5;
    ESP_ERROR_CHECK(httpd_start(&server, &cfg));
    const httpd_uri_t root = {.uri = "/", .method = HTTP_GET, .handler = root_handler};
    const httpd_uri_t status = {.uri = "/status", .method = HTTP_GET, .handler = status_handler};
    const httpd_uri_t upload = {.uri = "/upload", .method = HTTP_POST, .handler = upload_handler};
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &root));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &status));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &upload));
    ESP_LOGI(TAG, "Join Wi-Fi %s, then open http://192.168.4.1/", AP_SSID);
}
