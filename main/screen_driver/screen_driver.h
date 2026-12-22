#ifndef SCREEN_DRIVER_H
#define SCREEN_DRIVER_H

#include "esp_err.h"
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#define SCREEN_WIDTH       480
#define SCREEN_HEIGHT      720
#define SCREEN_FRAME_BYTES (SCREEN_WIDTH * SCREEN_HEIGHT / 2)

typedef enum {
    SCREEN_COLOR_BLACK  = 0x0,
    SCREEN_COLOR_WHITE  = 0x1,
    SCREEN_COLOR_YELLOW = 0x2,
    SCREEN_COLOR_RED    = 0x3,
    SCREEN_COLOR_BLUE   = 0x5,
    SCREEN_COLOR_GREEN  = 0x6,
} screen_color_t;

typedef esp_err_t (*screen_frame_reader_t)(void *ctx, size_t offset, uint8_t *buf, size_t len);
esp_err_t screen_driver_init(void);
esp_err_t screen_driver_show_image(screen_frame_reader_t reader, void *ctx);
esp_err_t screen_driver_fill(screen_color_t color);
esp_err_t screen_driver_show_bars(void);
esp_err_t screen_driver_deep_sleep(void);
bool screen_driver_refresh_observed(void);

#endif
