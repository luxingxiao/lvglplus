/* SPDX-License-Identifier: Apache-2.0 */
#include "internal.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#define STATE_LIMIT 32768
static const char caps[] =
    "{\"a2uiRendererCapabilities\":{\"1.0\":{\"supportedCatalogIds\":[\"" LVP_A2UI_CATALOG
    "\",\"" LVP_A2UI_CARD_CATALOG "\"]}}}";
const char *lvp_a2ui_capabilities_metadata(void) {
    return caps;
}
static int add_copy(cJSON *o, const char *key, const cJSON *value) {
    cJSON *copy = value ? cJSON_Duplicate(value, 1) : cJSON_CreateNull();
    if (copy && cJSON_AddItemToObject(o, key, copy))
        return 1;
    cJSON_Delete(copy);
    return 0;
}
static int within_nodes(const cJSON *v, unsigned depth, unsigned *remaining) {
    if (!*remaining || depth > 16)
        return 0;
    --*remaining;
    for (const cJSON *child = v->child; child; child = child->next)
        if (!within_nodes(child, depth + 1, remaining))
            return 0;
    return 1;
}
static int bounded(cJSON *v) {
    unsigned remaining = 1024;
    if (!within_nodes(v, 0, &remaining))
        return 0;
    char *s = cJSON_PrintUnformatted(v);
    if (!s)
        return 0;
    int ok = strlen(s) <= STATE_LIMIT;
    cJSON_free(s);
    return ok;
}
/* Read back writable SDK signals before applying an agent patch or emitting
 * context. The data snapshot and the rendered view commit independently. */
static cJSON *snapshot(lvp_a2ui *a) {
    cJSON *copy = cJSON_Duplicate(a->data, 1);
    if (!copy)
        return NULL;
    for (unsigned i = 0; i < a->active.count; i++) {
        a2_binding *b = &a->active.bindings[i];
        if (!b->numeric)
            continue;
        const lvp_value *v = lvp_get(lvp_source_context(a->active.source), i);
        const cJSON *old = a2_get(copy, b->path);
        if ((old ? old->valuedouble : b->min) == v->number)
            continue;
        cJSON *number = cJSON_CreateNumber(v->number);
        int ok = number && a2_put(&copy, b->path, number);
        cJSON_Delete(number);
        if (!ok) {
            cJSON_Delete(copy);
            return NULL;
        }
    }
    return copy;
}
static lvp_command_status action(const char *name, uint32_t request, void *user) {
    (void)request;
    lvp_a2ui *a = user;
    if (a->busy)
        return LVP_COMMAND_FAILED;
    a->busy = 1;
    int sent = 0;
    char *wire = NULL, *meta = NULL;
    cJSON *data = snapshot(a), *msg = cJSON_CreateObject(), *metadata = cJSON_Parse(caps);
    const cJSON *event = field(a->active.events, name);
    if (!data || !msg || !metadata || !event)
        goto done;
    const char *now = a->cfg.timestamp(a->cfg.user);
    if (!now || !*now || !cJSON_AddStringToObject(msg, "version", "1.0"))
        goto done;
    cJSON *body = cJSON_AddObjectToObject(msg, "action");
    if (!body || !cJSON_AddStringToObject(body, "name", str(event, "name")) ||
        !cJSON_AddStringToObject(body, "sourceComponentId", name) ||
        !cJSON_AddStringToObject(body, "surfaceId", a->id) ||
        !cJSON_AddStringToObject(body, "timestamp", now))
        goto done;
    cJSON *context = cJSON_AddObjectToObject(body, "context");
    if (!context)
        goto done;
    const cJSON *template = field(event, "context");
    for (const cJSON *p = template ? template->child : NULL; p; p = p->next) {
        const cJSON *v = cJSON_IsObject(p) ? a2_get(data, str(p, "@path")) : p;
        if (cJSON_IsObject(v) || cJSON_IsArray(v) ||
            (cJSON_IsString(v) && strlen(v->valuestring) > LVP_STRING_MAX) ||
            !add_copy(context, p->string, v))
            goto done;
    }
    if (a->send_model) {
        cJSON *dm = cJSON_AddObjectToObject(metadata, "a2uiRendererDataModel");
        if (!dm || !cJSON_AddStringToObject(dm, "version", "1.0"))
            goto done;
        cJSON *surfaces = cJSON_AddObjectToObject(dm, "surfaces");
        if (!surfaces || !add_copy(surfaces, a->id, data))
            goto done;
    }
    wire = cJSON_PrintUnformatted(msg);
    meta = cJSON_PrintUnformatted(metadata);
    if (wire && strlen(wire) <= LVP_A2UI_MAX_FRAME && meta)
        sent = a->cfg.send(a->cfg.user, wire, meta);
done:
    cJSON_free(wire);
    cJSON_free(meta);
    cJSON_Delete(data);
    cJSON_Delete(msg);
    cJSON_Delete(metadata);
    a->busy = 0;
    return sent ? LVP_COMMAND_SUCCEEDED : LVP_COMMAND_FAILED;
}
static void clear(lvp_a2ui *a) {
    a2_release(&a->active);
    cJSON_Delete(a->components);
    cJSON_Delete(a->data);
    a->components = a->data = NULL;
    a->id[0] = 0;
    a->send_model = 0;
}
lvp_a2ui *lvp_a2ui_create(const lvp_a2ui_config *cfg) {
    return lvp_a2ui_create_with_resources(cfg, NULL);
}
lvp_a2ui *lvp_a2ui_create_with_resources(const lvp_a2ui_config *cfg, const lvp_a2ui_resources *resources) {
    if (!cfg || !cfg->width || !cfg->height || cfg->width > 4096 || cfg->height > 4096 || !cfg->present ||
        !cfg->send || !cfg->timestamp)
        return NULL;
    lvp_a2ui *a = calloc(1, sizeof(*a));
    if (a) {
        a->cfg = *cfg;
        if (resources)
            a->resources = *resources;
    }
    return a;
}
void lvp_a2ui_destroy(lvp_a2ui *a) {
    if (!a)
        return;
    if (a->active.source)
        a->cfg.present(a->cfg.user, NULL);
    clear(a);
    free(a);
}
static int merge_defs(cJSON *defs, const cJSON *list, int cards) {
    if (!cJSON_IsArray(list) || !list->child || cJSON_GetArraySize(list) > A2_COMPONENTS)
        return 0;
    const char *ids[A2_COMPONENTS];
    unsigned n = 0;
    for (cJSON *c = list->child; c; c = c->next) {
        if (!a2_component_ok(c, cards))
            return 0;
        const char *id = str(c, "id");
        if (!strcmp(id, "a2-page"))
            return 0;
        for (unsigned i = 0; i < n; i++)
            if (!strcmp(ids[i], id))
                return 0;
        ids[n++] = id;
        cJSON_DeleteItemFromObjectCaseSensitive(defs, id);
        if (!add_copy(defs, id, c))
            return 0;
    }
    return cJSON_GetArraySize(defs) <= A2_COMPONENTS && bounded(defs);
}
static const char *process(lvp_a2ui *a, cJSON *msg, char *error, size_t cap) {
    if (!cJSON_IsObject(msg) || cJSON_GetArraySize(msg) != 2 || !str(msg, "version") ||
        strcmp(str(msg, "version"), "1.0"))
        return "Expected A2UI version 1.0 and one operation";
    cJSON *body = msg->child;
    if (!strcmp(body->string, "version"))
        body = body->next;
    const char *op = body->string, *id = str(body, "surfaceId");
    if (!id || !*id || strlen(id) >= sizeof(a->id))
        return "Invalid surfaceId";
    int create = !strcmp(op, "createSurface");
    if (create && a->id[0])
        return "Delete the active surface before creating another";
    if (!create && strcmp(a->id, id))
        return "Unknown surface";
    if (!strcmp(op, "deleteSurface")) {
        if (!a2_fields(body, "surfaceId"))
            return "Invalid deleteSurface";
        if (a->active.source && !a->cfg.present(a->cfg.user, NULL))
            return "Unmount failed";
        clear(a);
        return NULL;
    }
    if (!strcmp(op, "updateDataModel")) {
        const cJSON *p = field(body, "path");
        const char *path = p ? cJSON_GetStringValue(p) : "/";
        cJSON *next = snapshot(a);
        if (!a2_fields(body, "surfaceId path value") || !next || !a2_put(&next, path, field(body, "value")) ||
            !bounded(next) || !a2_apply(&a->active, next, 0)) {
            cJSON_Delete(next);
            return "Invalid data patch or bound value";
        }
        if (!a2_apply(&a->active, next, 1)) {
            cJSON_Delete(next);
            return "Cannot update SDK model";
        }
        cJSON_Delete(a->data);
        a->data = next;
        return NULL;
    }
    if (!create && strcmp(op, "updateComponents"))
        return "Unsupported A2UI operation";
    if (!a2_fields(body, create ? "surfaceId catalogId sendDataModel components dataModel"
                                : "surfaceId components"))
        return "Unknown operation field";
    cJSON *initial = field(body, "dataModel"), *send = field(body, "sendDataModel"),
          *list = field(body, "components");
    const char *catalog = str(body, "catalogId");
    int cards = create ? catalog && !strcmp(catalog, LVP_A2UI_CARD_CATALOG) : a->cards;
    if (create && (!catalog || (!cards && strcmp(catalog, LVP_A2UI_CATALOG)) ||
                   (initial && !cJSON_IsObject(initial)) || (send && !cJSON_IsBool(send))))
        return "Unsupported catalog or invalid surface options";
    cJSON *defs = create ? cJSON_CreateObject() : cJSON_Duplicate(a->components, 1);
    cJSON *data = create ? (initial ? cJSON_Duplicate(initial, 1) : cJSON_CreateObject()) : snapshot(a);
    a2_view candidate = {0};
    const char *failure = NULL;
    if (!defs || !data || !bounded(data) || (!list && !create) || (list && !merge_defs(defs, list, cards))) {
        failure = "Invalid component definition or capacity exceeded";
        goto done;
    }
    int built = a2_build(a, defs, data, &candidate, error, cap);
    if (built < 0) {
        failure = "Invalid component graph, data binding or XML";
        goto done;
    }
    if (built) {
        lvp_context *ctx = lvp_source_context(candidate.source);
        lvp_set_command_handler(ctx, action, a);
        if (!a->cfg.present(a->cfg.user, ctx)) {
            failure = "Renderer rejected candidate";
            goto done;
        }
        a2_release(&a->active);
        a->active = candidate;
        candidate = (a2_view){0};
    }
    cJSON_Delete(a->components);
    a->components = defs;
    defs = NULL;
    cJSON_Delete(a->data);
    a->data = data;
    data = NULL;
    if (create) {
        strcpy(a->id, id);
        a->cards = cards;
        a->send_model = cJSON_IsTrue(send);
    }
done:
    a2_release(&candidate);
    cJSON_Delete(defs);
    cJSON_Delete(data);
    return failure;
}
static int unambiguous(const cJSON *v) {
    if (cJSON_IsNumber(v) && !isfinite(v->valuedouble))
        return 0;
    for (const cJSON *p = v->child; p; p = p->next) {
        if (p->string && field(v, p->string) != p)
            return 0;
        if (!unambiguous(p))
            return 0;
    }
    return 1;
}
/* A recognized surface gives the agent enough context to correct its next message. */
static void report_error(lvp_a2ui *a, const cJSON *msg, const char *reason) {
    const char *id = NULL;
    for (const cJSON *p = msg ? msg->child : NULL; p && !id; p = p->next)
        id = str(p, "surfaceId");
    if (!id || !*id || strlen(id) >= A2_ID)
        return;
    cJSON *reply = cJSON_CreateObject();
    cJSON *err = reply ? cJSON_AddObjectToObject(reply, "error") : NULL;
    if (err && cJSON_AddStringToObject(reply, "version", "1.0") &&
        cJSON_AddStringToObject(err, "code", "VALIDATION_FAILED") &&
        cJSON_AddStringToObject(err, "surfaceId", id) && cJSON_AddStringToObject(err, "path", "") &&
        cJSON_AddStringToObject(err, "message", reason)) {
        char *wire = cJSON_PrintUnformatted(reply);
        if (wire) {
            a->cfg.send(a->cfg.user, wire, caps);
            cJSON_free(wire);
        }
    }
    cJSON_Delete(reply);
}
lvp_result lvp_a2ui_receive(lvp_a2ui *a, const char *json, size_t bytes, char *error, size_t cap) {
    if (error && cap)
        *error = 0;
    const char *failure = "Invalid JSON envelope";
    cJSON *msg = NULL;
    if (!a || a->busy || !json || !bytes || bytes > LVP_A2UI_MAX_FRAME || memchr(json, 0, bytes))
        goto done;
    for (size_t i = 0; i + 1 < bytes; i++)
        if (json[i] == '\\') {
            i++;
            if (bytes - i >= 5 && !memcmp(json + i, "u0000", 5))
                goto done;
        }
    /* Reject structurally oversized frames before allocating the cJSON tree. */
    unsigned tokens = 0;
    int quoted = 0;
    for (size_t i = 0; i < bytes; i++) {
        char ch = json[i];
        if (quoted && ch == '\\') {
            i++;
            continue;
        }
        if (ch == '"')
            quoted = !quoted;
        else if (!quoted && (ch == ',' || ch == '{' || ch == '[') && ++tokens > 1024)
            goto done;
    }
    const char *end = NULL;
    msg = cJSON_ParseWithLengthOpts(json, bytes, &end, 0);
    if (!msg || !unambiguous(msg))
        goto done;
    while (end < json + bytes && isspace((unsigned char)*end))
        end++;
    if (end != json + bytes)
        goto done;
    a->busy = 1;
    failure = process(a, msg, error, cap);
    if (failure)
        report_error(a, msg, error && cap && *error ? error : failure);
    a->busy = 0;
done:
    if (failure && error && cap && !*error)
        snprintf(error, cap, "%s", failure);
    cJSON_Delete(msg);
    return failure ? LVP_ERROR : LVP_OK;
}
