/* SPDX-License-Identifier: Apache-2.0 */
#include "internal.h"
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
int a2_id(const char *s) {
    if (!s || !*s || strlen(s) >= A2_ID || !(isalpha((unsigned char)*s) || *s == '_'))
        return 0;
    return strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") == strlen(s);
}
int a2_fields(const cJSON *o, const char *allowed) {
    if (!cJSON_IsObject(o))
        return 0;
    for (const cJSON *p = o->child; p; p = p->next) {
        size_t n = strlen(p->string);
        const char *k = allowed;
        for (;;) {
            if (!*k)
                return 0;
            size_t m = strcspn(k, " ");
            if (m == n && !memcmp(k, p->string, n))
                break;
            k += m;
            if (*k)
                k++;
        }
    }
    return 1;
}
int a2_path(const char *path) {
    if (!path || *path != '/' || strlen(path) >= A2_PATH)
        return 0;
    for (const char *p = path; *p; p++)
        if (*p == '~' && p[1] != '0' && p[1] != '1')
            return 0;
    return 1;
}
static const char *segment(const char *p, char key[A2_PATH]) {
    char *q = key;
    while (*p && *p != '/') {
        if (*p == '~') {
            p++;
            *q++ = *p++ == '1' ? '/' : '~';
        } else
            *q++ = *p++;
    }
    *q = 0;
    return p;
}
static int index_of(const char *s) {
    if (!*s || (*s == '0' && s[1]) || strlen(s) > 5 || strspn(s, "0123456789") != strlen(s))
        return -1;
    return atoi(s);
}
const cJSON *a2_get(const cJSON *model, const char *path) {
    if (!a2_path(path))
        return NULL;
    if (!strcmp(path, "/"))
        return model;
    while (*path && model) {
        char key[A2_PATH];
        path = segment(path + 1, key);
        model = cJSON_IsArray(model) ? cJSON_GetArrayItem(model, index_of(key)) : field(model, key);
    }
    return model;
}
/* Changes only a staged copy. */
int a2_put(cJSON **model, const char *path, const cJSON *value) {
    if (!a2_path(path) || !value)
        return 0;
    if (!strcmp(path, "/")) {
        cJSON *next = cJSON_IsNull(value) ? cJSON_CreateObject() : cJSON_Duplicate(value, 1);
        if (!cJSON_IsObject(next)) {
            cJSON_Delete(next);
            return 0;
        }
        cJSON_Delete(*model);
        *model = next;
        return 1;
    }
    cJSON *parent = *model;
    while (*path) {
        char key[A2_PATH];
        path = segment(path + 1, key);
        int array = cJSON_IsArray(parent), i = array ? index_of(key) : -1;
        if ((array && i < 0) || (!array && !cJSON_IsObject(parent)))
            return 0;
        cJSON *old = array ? cJSON_GetArrayItem(parent, i) : field(parent, key);
        if (*path && old) {
            parent = old;
            continue;
        }
        if (!*path && cJSON_IsNull(value)) {
            if (old)
                cJSON_Delete(cJSON_DetachItemViaPointer(parent, old));
            return 1;
        }
        cJSON *v = *path ? cJSON_CreateObject() : cJSON_Duplicate(value, 1);
        if (!v)
            return 0;
        int ok = array ? (old ? cJSON_ReplaceItemInArray(parent, i, v)
                              : i == cJSON_GetArraySize(parent) && cJSON_AddItemToArray(parent, v))
                       : (old ? cJSON_ReplaceItemInObjectCaseSensitive(parent, key, v)
                              : cJSON_AddItemToObject(parent, key, v));
        if (!ok) {
            cJSON_Delete(v);
            return 0;
        }
        parent = v;
    }
    return 1;
}
int a2_apply(const a2_view *view, const cJSON *data, int write) {
    lvp_context *ctx = lvp_source_context(view->source);
    if (write && ctx)
        lvp_batch_begin(ctx);
    int ok = 1;
    for (unsigned i = 0; i < view->count && ok; i++) {
        const a2_binding *b = &view->bindings[i];
        const cJSON *v = a2_get(data, b->path);
        if (b->numeric) {
            ok = !v || (cJSON_IsNumber(v) && isfinite(v->valuedouble) && v->valuedouble >= b->min &&
                        v->valuedouble <= b->max && floor(v->valuedouble) == v->valuedouble);
            if (ok && write)
                ok = lvp_set_number(ctx, i, v ? v->valuedouble : b->min, 0, LVP_VALID) == LVP_OK;
        } else {
            ok = !v || (cJSON_IsString(v) && strlen(v->valuestring) <= LVP_STRING_MAX);
            if (ok && write)
                ok = lvp_set_string(ctx, i, v ? v->valuestring : "", 0, LVP_VALID) == LVP_OK;
        }
    }
    if (write && ctx)
        lvp_batch_end(ctx);
    return ok;
}
