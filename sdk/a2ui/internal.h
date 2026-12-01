/* SPDX-License-Identifier: Apache-2.0 */
#ifndef LVP_A2UI_INTERNAL_H
#define LVP_A2UI_INTERNAL_H
#include "cJSON.h"
#include "lvglplus_a2ui.h"
#include "lvglplus_source.h"
#include <string.h>
#define A2_COMPONENTS 64
#define A2_PATH 128
#define A2_ID 64
typedef struct {
    char path[A2_PATH];
    int numeric, min, max;
} a2_binding;
typedef struct {
    lvp_source *source;
    cJSON *events;
    a2_binding *bindings;
    unsigned count;
} a2_view;
struct lvp_a2ui {
    lvp_a2ui_config cfg;
    lvp_a2ui_resources resources;
    int cards;
    char id[A2_ID];
    int send_model, busy;
    cJSON *components, *data;
    a2_view active;
};
static inline cJSON *field(const cJSON *obj, const char *name) {
    return cJSON_GetObjectItemCaseSensitive(obj, name);
}
static inline const char *str(const cJSON *obj, const char *name) {
    return cJSON_GetStringValue(field(obj, name));
}
int a2_id(const char *s);
int a2_fields(const cJSON *o, const char *allowed);
int a2_path(const char *path);
const cJSON *a2_get(const cJSON *model, const char *path);
int a2_put(cJSON **model, const char *path, const cJSON *value);
int a2_component_ok(cJSON *c, int cards);
void a2_release(a2_view *v);
/* 1 complete, 0 forward reference, -1 invalid. */
int a2_build(const lvp_a2ui *session, cJSON *defs, cJSON *data, a2_view *out, char *err, size_t cap);
int a2_apply(const a2_view *v, const cJSON *data, int write);
#endif
