/* SPDX-License-Identifier: Apache-2.0 */
#include "lvgl.h"
#include "lvglplus_a2ui.h"
#include "lvglplus_ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    lvp_ui *view;
    lvp_context *ctx;
} screen;
static int present(void *user, lvp_context *next) {
    screen *s = user;
    if (lvp_ui_present(&s->view, next, NULL) != LVP_OK)
        return 0;
    s->ctx = next;
    return 1;
}
static const char *timestamp(void *user) {
    (void)user;
    static char iso[32];
    time_t now = time(NULL);
    struct tm *t = gmtime(&now);
    return t && strftime(iso, sizeof(iso), "%Y-%m-%dT%H:%M:%SZ", t) ? iso : NULL;
}
static int send_message(void *user, const char *msg, const char *meta) {
    (void)user;
    return printf("{\"message\":%s,\"metadata\":%s}\n", msg, meta) > 0 && fflush(stdout) == 0;
}
static int tap(screen *s, const char *id, uint64_t *now) {
    const lvp_schema *schema = lvp_get_schema(s->ctx);
    for (unsigned i = 0; i < schema->node_count; i++)
        if (!strcmp(schema->nodes[i].id, id)) {
            int32_t x, y, w, h;
            if (lvp_ui_bounds(s->view, i, &x, &y, &w, &h) != LVP_OK)
                return 0;
            for (int pressed = 1; pressed >= 0; pressed--) {
                lvp_ui_pointer(s->view, x + w / 2, y + h / 2, pressed);
                *now += 50;
                lvp_ui_tick(s->view, *now);
            }
            return 1;
        }
    return 0;
}
static int write_image(lvp_ui *view, const char *path) {
    FILE *file = fopen(path, "wb");
    if (!file)
        return 0;
    unsigned w = lvp_ui_width(view), h = lvp_ui_height(view);
    fprintf(file, "P6\n%u %u\n255\n", w, h);
    const uint8_t *pixels = lvp_ui_pixels(view);
    for (unsigned i = 0; i < w * h; i++) {
        uint8_t rgb[] = {pixels[4 * i + 2], pixels[4 * i + 1], pixels[4 * i]};
        if (fwrite(rgb, 1, 3, file) != 3) {
            fclose(file);
            return 0;
        }
    }
    return fclose(file) == 0;
}
int main(int argc, char **argv) {
    const char *taps[8], *out = NULL;
    unsigned cursor = 0, count = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--tap") && i + 1 < argc && count < 8)
            taps[count++] = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc)
            out = argv[++i];
        else
            return 2;
    }
    lv_init();
    screen s = {0};
    lvp_a2ui_config cfg = {320, 240, &s, present, timestamp, send_message};
    lvp_a2ui *a = lvp_a2ui_create(&cfg);
    if (!a)
        return 1;
    char line[LVP_A2UI_MAX_FRAME + 2], error[256];
    int status = 0;
    uint64_t now = 0;
    while (fgets(line, sizeof(line), stdin)) {
        size_t n = strcspn(line, "\n");
        if (lvp_a2ui_receive(a, line, n, error, sizeof(error)) != LVP_OK) {
            fprintf(stderr, "%s\n", error);
            status = 1;
            break;
        }
        if (!s.view)
            continue;
        now += 50;
        lvp_ui_tick(s.view, now);
        while (cursor < count && tap(&s, taps[cursor], &now))
            cursor++;
        if (out && !write_image(s.view, out)) {
            status = 1;
            break;
        }
    }
    lvp_a2ui_destroy(a);
    lv_deinit();
    return status || cursor != count;
}
