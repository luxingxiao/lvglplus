/* SPDX-License-Identifier: Apache-2.0 */
#include "internal.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

static int binding(const cJSON *v) {
    return a2_fields(v, "@path") && a2_path(str(v, "@path"));
}
static int event_ok(const cJSON *action) {
    cJSON *e = field(action, "event"), *ctx = field(e, "context");
    if (!a2_fields(action, "event") || !a2_fields(e, "name context") || !a2_id(str(e, "name")) ||
        (ctx && !cJSON_IsObject(ctx)))
        return 0;
    for (cJSON *p = ctx ? ctx->child : NULL; p; p = p->next)
        if (cJSON_IsArray(p) || (cJSON_IsObject(p) && !binding(p)))
            return 0;
    return 1;
}
int a2_component_ok(cJSON *c) {
    const char *kind = str(c, "component");
    if (!a2_id(str(c, "id")) || !kind)
        return 0;
    if (!strcmp(kind, "Row") || !strcmp(kind, "Column")) {
        cJSON *kids = field(c, "children");
        if (!a2_fields(c, "id component children") || !cJSON_IsArray(kids) ||
            cJSON_GetArraySize(kids) > A2_COMPONENTS)
            return 0;
        for (cJSON *k = kids->child; k; k = k->next) {
            if (!a2_id(cJSON_GetStringValue(k)))
                return 0;
            for (cJSON *earlier = kids->child; earlier != k; earlier = earlier->next)
                if (!strcmp(earlier->valuestring, k->valuestring))
                    return 0;
        }
        return 1;
    }
    if (!strcmp(kind, "Text")) {
        cJSON *v = field(c, "text");
        return a2_fields(c, "id component text") &&
               ((cJSON_IsString(v) && strlen(v->valuestring) <= LVP_STRING_MAX) || binding(v));
    }
    if (!strcmp(kind, "Button"))
        return a2_fields(c, "id component child action") && a2_id(str(c, "child")) &&
               event_ok(field(c, "action"));
    if (!strcmp(kind, "Slider"))
        return a2_fields(c, "id component value") && binding(field(c, "value"));
    return 0;
}
typedef struct {
    char *s;
    size_t len, capacity;
} buffer;
static int append(buffer *b, const char *s, size_t n) {
    size_t need = b->len + n + 1;
    if (need > 32768)
        return 0;
    if (need > b->capacity) {
        size_t cap = b->capacity ? b->capacity * 2 : 256;
        if (cap < need)
            cap = need;
        if (cap > 32768)
            cap = 32768;
        char *p = realloc(b->s, cap);
        if (!p)
            return 0;
        b->s = p;
        b->capacity = cap;
    }
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = 0;
    return 1;
}
static int add(buffer *b, const char *s) {
    return append(b, s, strlen(s));
}
static int escape(buffer *b, const char *p) {
    while (*p) {
        size_t n = strcspn(p, "&<>\"\r\n\t");
        if (!append(b, p, n))
            return 0;
        p += n;
        if (!*p)
            break;
        const char *replacement = *p == '&'    ? "&amp;"
                                  : *p == '<'  ? "&lt;"
                                  : *p == '>'  ? "&gt;"
                                  : *p == '"'  ? "&quot;"
                                  : *p == '\r' ? "&#13;"
                                  : *p == '\n' ? "&#10;"
                                               : "&#9;";
        if (!add(b, replacement))
            return 0;
        p++;
    }
    return 1;
}
typedef struct {
    buffer ui, model;
    cJSON *defs;
    a2_view *view;
    const cJSON *seen[A2_COMPONENTS];
    unsigned seen_count;
} compiler;
static int visit(compiler *c, const cJSON *node) {
    for (unsigned i = 0; i < c->seen_count; i++)
        if (c->seen[i] == node)
            return 0;
    if (c->seen_count >= A2_COMPONENTS)
        return 0;
    c->seen[c->seen_count++] = node;
    return 1;
}
static int emit_binding(compiler *c, const char *path, int numeric) {
    a2_view *v = c->view;
    unsigned i = 0;
    while (i < v->count && strcmp(v->bindings[i].path, path))
        i++;
    if (i < v->count && v->bindings[i].numeric != numeric)
        return 0;
    char name[24];
    snprintf(name, sizeof(name), "s%u", i);
    if (i == v->count) {
        a2_binding *next = realloc(v->bindings, (i + 1) * sizeof(*next));
        if (!next)
            return 0;
        v->bindings = next;
        strcpy(next[i].path, path);
        next[i].numeric = numeric;
        v->count++;
        if (!add(&c->model, "<signal name=\"") || !add(&c->model, name) ||
            !add(&c->model, numeric ? "\" type=\"integer\"/>" : "\" type=\"string\"/>"))
            return 0;
    }
    return add(&c->ui, numeric ? "<bind property=\"value\" direction=\"two-way\" signal=\""
                               : "<bind property=\"text\" format=\"%s\" signal=\"") &&
           add(&c->ui, name) && add(&c->ui, "\"/>");
}
static int node(compiler *c, const char *id, unsigned depth) {
    cJSON *v = field(c->defs, id);
    if (!v)
        return 0;
    if (depth > 24 || !visit(c, v))
        return -1;
    const char *kind = str(v, "component");
    buffer *ui = &c->ui;
    if (!strcmp(kind, "Column") || !strcmp(kind, "Row")) {
        if (!add(ui, "<panel width=\"100%\" height=\"content\" gap=\"4\" direction=\"") ||
            !add(ui, !strcmp(kind, "Row") ? "row" : "column") || !add(ui, "\" id=\"") || !add(ui, id) ||
            !add(ui, "\">"))
            return -1;
        for (cJSON *k = field(v, "children")->child; k; k = k->next) {
            int r = node(c, k->valuestring, depth + 1);
            if (r != 1)
                return r;
        }
        return add(ui, "</panel>") ? 1 : -1;
    }
    if (!strcmp(kind, "Slider")) {
        return add(ui, "<slider width=\"80%\" min=\"0\" max=\"100\" id=\"") && add(ui, id) &&
                       add(ui, "\">") && emit_binding(c, str(field(v, "value"), "@path"), 1) &&
                       add(ui, "</slider>")
                   ? 1
                   : -1;
    }
    int button = !strcmp(kind, "Button");
    cJSON *label = v;
    if (button) {
        label = field(c->defs, str(v, "child"));
        if (!label)
            return 0;
        if (strcmp(str(label, "component"), "Text") || !visit(c, label))
            return -1;
        cJSON *e = cJSON_Duplicate(field(field(v, "action"), "event"), 1);
        if (!e || !cJSON_AddItemToObject(c->view->events, id, e)) {
            cJSON_Delete(e);
            return -1;
        }
        if (!add(&c->model, "<command name=\"") || !add(&c->model, id) || !add(&c->model, "\"/>"))
            return -1;
    }
    if (!add(ui, button ? "<button height=\"40\" id=\"" : "<text id=\"") || !add(ui, id) || !add(ui, "\""))
        return -1;
    cJSON *text = field(label, "text");
    if (cJSON_IsString(text)) {
        if (!add(ui, " text=\"") || !escape(ui, text->valuestring) || !add(ui, "\">"))
            return -1;
    } else if (!add(ui, ">") || !emit_binding(c, str(text, "@path"), 0))
        return -1;
    if (button && (!add(ui, "<on event=\"click\" command=\"") || !add(ui, id) || !add(ui, "\"/>")))
        return -1;
    return add(ui, button ? "</button>" : "</text>") ? 1 : -1;
}
void a2_release(a2_view *v) {
    lvp_source_destroy(v->source);
    free(v->bindings);
    cJSON_Delete(v->events);
    *v = (a2_view){0};
}
int a2_build(const lvp_a2ui_config *cfg, cJSON *defs, cJSON *data, a2_view *out, char *err, size_t cap) {
    compiler c = {0};
    int result = -1;
    c.defs = defs;
    c.view = out;
    char manifest[160];
    snprintf(manifest, sizeof(manifest),
             "{\"formatVersion\":1,\"lvglVersion\":\"9.5.0\",\"targets\":[{\"width\":%u,\"height\":%u}]}",
             cfg->width, cfg->height);
    out->events = cJSON_CreateObject();
    if (!out->events ||
        !add(&c.ui, "<dashboard version=\"1\"><page id=\"a2-page\" direction=\"column\" padding=\"4\">") ||
        !add(&c.model, "<model version=\"1\">"))
        goto done;
    result = node(&c, "root", 0);
    if (result != 1)
        goto done;
    result = -1;
    if (!add(&c.ui, "</page></dashboard>") || !add(&c.model, "</model>"))
        goto done;
    out->source = lvp_source_load(manifest, c.ui.s, c.model.s, NULL, NULL, err, cap);
    if (out->source && a2_apply(out, data, 0) && a2_apply(out, data, 1))
        result = 1;
done:
    free(c.ui.s);
    free(c.model.s);
    if (result != 1)
        a2_release(out);
    return result;
}
