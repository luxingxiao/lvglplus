/* SPDX-License-Identifier: Apache-2.0 */
#include "lvgl.h"
#include "lvglplus_a2ui.h"
#include "lvglplus_ui.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            fprintf(stderr, "line %d: %s\n", __LINE__, #x);                                                  \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)

typedef struct {
    lv_obj_t *panel;
    lvp_ui *view;
} host;
static int mount(void *user, lvp_context *ctx) {
    host *h = user;
    if (ctx && !h->view) {
        h->view = lvp_ui_embed(ctx, h->panel);
        return h->view != NULL;
    }
    return lvp_ui_present(&h->view, ctx, NULL) == LVP_OK;
}
static const char *timestamp(void *user) {
    (void)user;
    return "2026-12-01T00:00:00Z";
}
static int send_msg(void *user, const char *msg, const char *meta) {
    (void)user;
    (void)msg;
    (void)meta;
    return 1;
}
static const char *asset(void *user, const char *id) {
    (void)user;
    return !strcmp(id, "sun") ? "A:weather/sun.png" : NULL;
}
static int receive(lvp_a2ui *a, const char *msg) {
    char error[256];
    return lvp_a2ui_receive(a, msg, strlen(msg), error, sizeof(error)) == LVP_OK;
}
int main(void) {
    lv_init();
    lv_display_t *display = lv_display_create(466, 466);
    lv_obj_t *screen = lv_display_get_screen_active(display);
    host h = {lv_obj_create(screen), NULL};
    lv_obj_set_size(h.panel, 220, 104);
    static const uint8_t pixel[4] = {255, 255, 255, 255};
    static const lv_image_dsc_t sun = {.header = {.magic = LV_IMAGE_HEADER_MAGIC,
                                                  .cf = LV_COLOR_FORMAT_ARGB8888,
                                                  .w = 1,
                                                  .h = 1,
                                                  .stride = 4},
                                       .data_size = sizeof(pixel),
                                       .data = pixel};
    CHECK(lvp_ui_register_image("A:weather/sun.png", &sun) == LVP_OK);
    CHECK(lvp_ui_register_font("bodyFont", &lv_font_montserrat_20) == LVP_OK);
    const lvp_a2ui_resources resources = {
        "<styles><style name=\"body\" width=\"100%\" height=\"100%\" scroll=\"vertical\"/>"
        "<style name=\"reading\" width=\"100%\" font=\"bodyFont\"/></styles>",
        asset};
    lvp_a2ui_config cfg = {220, 104, &h, mount, timestamp, send_msg};
    lvp_a2ui *a = lvp_a2ui_create_with_resources(&cfg, &resources);
    CHECK(a);
    char passage[1501] = {0}, msg[4096];
    for (int i = 0; i < 500; i++)
        memcpy(passage + 3 * i, "晴", 3);
    snprintf(msg, sizeof(msg),
             "{\"version\":\"1.0\",\"createSurface\":{\"surfaceId\":\"card\",\"catalogId\":\"%s\","
             "\"components\":[{\"id\":\"root\",\"component\":\"Column\",\"style\":\"body\",\"children\":["
             "\"icon\",\"reading\",\"level\"]},"
             "{\"id\":\"icon\",\"component\":\"Image\",\"asset\":\"sun\"},"
             "{\"id\":\"reading\",\"component\":\"Text\",\"style\":\"reading\",\"text\":\"%s\"},"
             "{\"id\":\"level\",\"component\":\"Slider\",\"min\":10,\"max\":90,\"value\":{\"@path\":\"/"
             "level\"}}]}}",
             LVP_A2UI_CARD_CATALOG, passage);
    CHECK(receive(a, msg));
    lv_obj_t *reading = lvp_ui_object(h.view, "reading"), *root = lvp_ui_object(h.view, "root");
    CHECK(lv_obj_get_parent(lv_obj_get_parent(root)) == h.panel);
    CHECK(lv_display_get_screen_active(display) == screen);
    CHECK(lv_obj_has_flag(root, LV_OBJ_FLAG_SCROLLABLE) && lv_obj_get_scroll_dir(root) == LV_DIR_VER);
    CHECK(!strcmp(lv_label_get_text(reading), passage));
    CHECK(lv_obj_get_style_text_font(reading, LV_PART_MAIN) == &lv_font_montserrat_20);
    CHECK(lv_image_get_src(lvp_ui_object(h.view, "icon")) == &sun);
    lv_obj_t *slider = lvp_ui_object(h.view, "level");
    CHECK(lv_slider_get_min_value(slider) == 10 && lv_slider_get_max_value(slider) == 90 &&
          lv_slider_get_value(slider) == 10);
    CHECK(receive(a, "{\"version\":\"1.0\",\"updateDataModel\":{\"surfaceId\":\"card\",\"path\":\"/"
                     "level\",\"value\":90}}"));
    CHECK(!receive(a, "{\"version\":\"1.0\",\"updateDataModel\":{\"surfaceId\":\"card\",\"path\":\"/"
                      "level\",\"value\":9}}"));
    CHECK(lv_slider_get_value(slider) == 90);
    CHECK(!receive(a, "{\"version\":\"1.0\",\"updateComponents\":{\"surfaceId\":\"card\",\"components\":[{"
                      "\"id\":\"icon\",\"component\":\"Image\",\"asset\":\"absent\"}]}}"));
    CHECK(!receive(a, "{\"version\":\"1.0\",\"updateComponents\":{\"surfaceId\":\"card\",\"components\":[{"
                      "\"id\":\"reading\",\"component\":\"Text\",\"text\":\"x\",\"style\":\"absent\"}]}}"));
    CHECK(lvp_ui_object(h.view, "reading") == reading);
    CHECK(receive(a, "{\"version\":\"1.0\",\"updateComponents\":{\"surfaceId\":\"card\",\"components\":[{"
                     "\"id\":\"reading\",\"component\":\"Text\",\"text\":\"next\"}]}}"));
    CHECK(!strcmp(lv_label_get_text(lvp_ui_object(h.view, "reading")), "next"));
    CHECK(lv_obj_get_child_count(h.panel) == 1 && lv_display_get_screen_active(display) == screen);
    lvp_a2ui_destroy(a);
    CHECK(!h.view && lv_obj_get_child_count(h.panel) == 0 && lv_display_get_screen_active(display) == screen);
    lv_display_delete(display);
    lv_deinit();
    return 0;
}
