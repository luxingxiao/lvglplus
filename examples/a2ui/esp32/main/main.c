/* SPDX-License-Identifier: Apache-2.0 */
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lvglplus_a2ui.h"
#include "lvglplus_ui.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* Override in your BSP to initialize and return the display and register touch.
 * The default is a 240x240 memory display with an 8-line partial draw buffer. */
static void discard_pixels(lv_display_t *d, const lv_area_t *area, uint8_t *pixels) {
    (void)area;
    (void)pixels;
    lv_display_flush_ready(d);
}
__attribute__((weak)) lv_display_t *lvp_a2ui_board_display(void) {
    static uint8_t pixels[240 * 8 * 2] __attribute__((aligned(4)));
    lv_display_t *d = lv_display_create(240, 240);
    if (!d)
        return NULL;
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, pixels, NULL, sizeof(pixels), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, discard_pixels);
    return d;
}
typedef struct {
    lv_display_t *display;
    lvp_ui *view;
} device;
static int mount_ui(void *user, lvp_context *ctx) {
    device *d = user;
    return lvp_ui_present(&d->view, ctx, d->display) == LVP_OK;
}
static uint32_t uptime(void) {
    return (uint32_t)(esp_timer_get_time() / 1000);
}
static const char *timestamp(void *user) {
    (void)user;
    static char buf[32];
    time_t now = time(NULL);
    struct tm tm;
    return gmtime_r(&now, &tm) && strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm) ? buf : NULL;
}
static int send_action(void *user, const char *msg, const char *metadata) {
    (void)user;
    return printf("{\"message\":%s,\"metadata\":%s}\n", msg, metadata) > 0 && fflush(stdout) == 0;
}
void app_main(void) {
    lv_init();
    lv_tick_set_cb(uptime);
    device d = {.display = lvp_a2ui_board_display()};
    if (!d.display)
        return;
    lvp_a2ui_config cfg = {lv_display_get_horizontal_resolution(d.display),
                           lv_display_get_vertical_resolution(d.display),
                           &d,
                           mount_ui,
                           timestamp,
                           send_action};
    lvp_a2ui *session = lvp_a2ui_create(&cfg);
    char *line = malloc(LVP_A2UI_MAX_FRAME + 1);
    if (!line || !session) {
        free(line);
        lvp_a2ui_destroy(session);
        return;
    }
    fcntl(STDIN_FILENO, F_SETFL, O_NONBLOCK);
    size_t used = 0;
    int overflow = 0;
    for (;;) {
        char chunk[256], error[128];
        int n = read(STDIN_FILENO, chunk, sizeof(chunk));
        for (int i = 0; i < n; i++) {
            if (chunk[i] == '\n') {
                if (overflow)
                    fprintf(stderr, "A2UI frame too large\n");
                else if ((used == 5 || (used == 6 && line[5] == '\r')) && !memcmp(line, "?a2ui", 5)) {
                    printf("{\"ready\":true,\"metadata\":%s}\n", lvp_a2ui_capabilities_metadata());
                    fflush(stdout);
                } else if (used && lvp_a2ui_receive(session, line, used, error, sizeof(error)) != LVP_OK)
                    fprintf(stderr, "A2UI: %s\n", error);
                used = 0;
                overflow = 0;
            } else if (used < LVP_A2UI_MAX_FRAME)
                line[used++] = chunk[i];
            else
                overflow = 1;
        }
        if (d.view)
            lvp_ui_tick(d.view, uptime());
        else
            lv_timer_handler();
        vTaskDelay(1);
    }
}
