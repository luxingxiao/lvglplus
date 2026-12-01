/* SPDX-License-Identifier: Apache-2.0 */
#include "lvglplus_a2ui.h"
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
    lvp_context *ctx;
    int mounts, reject;
    char msg[1024], meta[1024];
} fixture;
static int mount(void *user, lvp_context *ctx) {
    fixture *f = user;
    if (ctx && f->reject)
        return 0;
    f->mounts++;
    f->ctx = ctx;
    return 1;
}
static int send_msg(void *user, const char *msg, const char *meta) {
    fixture *f = user;
    snprintf(f->msg, sizeof(f->msg), "%s", msg);
    snprintf(f->meta, sizeof(f->meta), "%s", meta);
    return 1;
}
static const char *now(void *user) {
    (void)user;
    return "2026-11-30T12:00:00Z";
}
static int receive(lvp_a2ui *s, const char *op, const char *fields) {
    char buf[4096], error[256];
    int n =
        snprintf(buf, sizeof(buf), "{\"version\":\"1.0\",\"%s\":{\"surfaceId\":\"panel\"%s}}", op, fields);
    return lvp_a2ui_receive(s, buf, (size_t)n, error, sizeof(error)) == LVP_OK;
}
int main(void) {
    fixture f = {0};
    lvp_a2ui_config cfg = {320, 240, &f, mount, now, send_msg};
    lvp_a2ui *a = lvp_a2ui_create(&cfg);
    CHECK(a);
    CHECK(receive(a, "createSurface", ",\"catalogId\":\"" LVP_A2UI_CATALOG "\",\"sendDataModel\":true"));
    CHECK(!receive(a, "createSurface", ",\"catalogId\":\"" LVP_A2UI_CATALOG "\""));
    CHECK(receive(a, "updateComponents",
                  ",\"components\":[{\"component\":\"Column\",\"id\":\"root\",\"children\":[\"s\",\"b\"]}]"));
    CHECK(!f.ctx);
    CHECK(receive(a, "updateDataModel", ",\"path\":\"/state\",\"value\":{\"a/b\":20,\"label\":\"OK\"}"));
    CHECK(receive(
        a, "updateComponents",
        ",\"components\":[{\"component\":\"Slider\",\"id\":\"s\",\"value\":{\"@path\":\"/state/"
        "a~1b\"}},{\"id\":\"b\",\"component\":\"Button\",\"child\":\"caption\",\"action\":{\"event\":{"
        "\"name\":\"apply\",\"context\":{\"level\":{\"@path\":\"/state/"
        "a~1b\"}}}}},{\"id\":\"caption\",\"component\":\"Text\",\"text\":{\"@path\":\"/state/label\"}}]"));
    CHECK(f.ctx && f.mounts == 1 && lvp_get(f.ctx, 0)->number == 20);
    CHECK(lvp_set_number(f.ctx, 0, 67, 1, LVP_VALID) == LVP_OK);
    CHECK(lvp_command(f.ctx, "b") > 0 && strstr(f.msg, "\"level\":67") && strstr(f.meta, "\"a/b\":67"));
    CHECK(receive(a, "updateDataModel", ",\"path\":\"/state/label\",\"value\":\"A & B\""));
    CHECK(f.mounts == 1 && lvp_get(f.ctx, 0)->number == 67 && !strcmp(lvp_get(f.ctx, 1)->text, "A & B"));
    CHECK(!receive(a, "updateDataModel", ",\"path\":\"/state/a~1b\",\"value\":101"));
    CHECK(strstr(f.msg, "VALIDATION_FAILED") && lvp_get(f.ctx, 0)->number == 67);
    CHECK(!receive(a, "updateComponents",
                   ",\"components\":[{\"id\":\"root\",\"component\":\"Row\",\"children\":[\"root\"]}]"));
    f.reject = 1;
    CHECK(!receive(a, "updateComponents",
                   ",\"components\":[{\"id\":\"root\",\"component\":\"Text\",\"text\":\"replace\"}]"));
    CHECK(f.mounts == 1 && lvp_command(f.ctx, "b") > 0 && strstr(f.msg, "apply"));
    f.reject = 0;
    CHECK(
        receive(a, "updateComponents",
                ",\"components\":[{\"id\":\"root\",\"component\":\"Text\",\"text\":\"<literal & text>\"}]"));
    CHECK(f.mounts == 2 && lvp_get_schema(f.ctx)->node_count == 2);
    CHECK(receive(a, "deleteSurface", "") && !f.ctx);
    CHECK(!receive(a, "updateDataModel", ",\"value\":{}"));
    const char *range = ",\"components\":[{\"id\":\"root\",\"component\":\"Slider\",\"min\":-20,\"max\":10,"
                        "\"value\":{\"@path\":\"/n\"}}]";
    CHECK(receive(a, "createSurface", ",\"catalogId\":\"" LVP_A2UI_CATALOG "\""));
    CHECK(!receive(a, "updateComponents", range));
    CHECK(receive(a, "deleteSurface", ""));
    CHECK(receive(a, "createSurface", ",\"catalogId\":\"" LVP_A2UI_CARD_CATALOG "\""));
    CHECK(receive(a, "updateComponents", range));
    CHECK(lvp_get(f.ctx, 0)->number == -20);
    CHECK(receive(a, "updateDataModel", ",\"path\":\"/n\",\"value\":10"));
    CHECK(!receive(a, "updateDataModel", ",\"path\":\"/n\",\"value\":11"));
    CHECK(!receive(a, "updateComponents",
                   ",\"components\":[{\"id\":\"root\",\"component\":\"Slider\",\"min\":10,\"max\":10,"
                   "\"value\":{\"@path\":\"/n\"}}]"));
    CHECK(lvp_get(f.ctx, 0)->number == 10);
    lvp_a2ui_destroy(a);
    return 0;
}
