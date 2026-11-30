/* SPDX-License-Identifier: Apache-2.0 */
#include "native_internal.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct lvp_source {
    arena storage;
    lvp_schema schema;
    lvp_context *context;
    char *replay;
    const char *cursor;
    lvp_source_reader reader;
    char buffer[1024], *line;
    size_t begin, end, line_cap;
    cJSON *pending;
    uint64_t pending_time, previous, now;
};
static const cJSON *field(const cJSON *obj, const char *key) {
    return cJSON_GetObjectItemCaseSensitive(obj, key);
}
static int uint_value(const cJSON *v, double max) {
    return cJSON_IsNumber(v) && v->valuedouble >= 0 && v->valuedouble <= max &&
           floor(v->valuedouble) == v->valuedouble;
}
static int quality(const cJSON *q) {
    static const char *const names[] = {"valid", "stale", "invalid", "disconnected"};
    if (!q)
        return LVP_VALID;
    if (cJSON_IsString(q))
        for (int i = 0; i < 4; i++)
            if (!strcmp(q->valuestring, names[i]))
                return i;
    return -1;
}
static const char *validate_record(lvp_source *s, cJSON *row, uint64_t *time) {
    const cJSON *at = field(row, "atMs"), *values = field(row, "values"), *times = field(row, "timestamps"),
                *qs = field(row, "qualities");
    if (!uint_value(at, 9007199254740991.) || at->valuedouble < s->previous || !cJSON_IsObject(values))
        return "Invalid replay time or values";
    *time = (uint64_t)at->valuedouble;
    const cJSON *maps[] = {times, qs};
    for (unsigned j = 0; j < 2; j++) {
        if (maps[j] && !cJSON_IsObject(maps[j]))
            return "Invalid replay metadata";
        for (const cJSON *v = maps[j] ? maps[j]->child : NULL; v; v = v->next)
            if (!field(values, v->string))
                return "Unknown replay metadata signal";
    }
    for (const cJSON *v = values->child; v; v = v->next) {
        int i = lvp_xml_signal_index(&s->schema, v->string);
        if (i < 0 || s->schema.signals[i].code_count)
            return "Invalid replay signal";
        unsigned type = s->schema.signals[i].type;
        const cJSON *t = field(times, v->string);
        if ((t && !uint_value(t, at->valuedouble)) || quality(field(qs, v->string)) < 0)
            return "Invalid replay metadata";
        if (type == LVP_STRING) {
            if (!cJSON_IsString(v) || strlen(v->valuestring) > LVP_STRING_MAX)
                return "Invalid string";
        } else if (type == LVP_BOOLEAN && cJSON_IsBool(v))
            continue;
        else if (!cJSON_IsNumber(v) || !isfinite(v->valuedouble) ||
                 (type == LVP_BOOLEAN && v->valuedouble != 0 && v->valuedouble != 1) ||
                 (type == LVP_ENUM && (!uint_value(v, s->schema.signals[i].choice_count - 1))) ||
                 (type == LVP_INTEGER &&
                  (floor(v->valuedouble) != v->valuedouble || fabs(v->valuedouble) > 2147483647.)))
            return "Invalid replay value";
    }
    return NULL;
}
static const char *read_line(lvp_source *s, size_t *length) {
    size_t used = 0;
    for (;;) {
        if (s->begin == s->end) {
            int count = s->reader.read(s->reader.user, s->buffer, sizeof(s->buffer));
            if (count < 0 || (size_t)count > sizeof(s->buffer))
                return "JSONL reader failed";
            if (!count)
                break;
            s->begin = 0;
            s->end = (size_t)count;
        }
        char *p = s->buffer + s->begin;
        char *lf = memchr(p, '\n', s->end - s->begin);
        size_t n = lf ? (size_t)(lf - p) : s->end - s->begin;
        if (used + n > 65536 || memchr(p, 0, n))
            return "Invalid JSONL record length or NUL";
        if (used + n + 1 > s->line_cap) {
            size_t cap = s->line_cap ? 2 * s->line_cap : 256;
            if (cap < used + n + 1)
                cap = used + n + 1;
            char *line = realloc(s->line, cap);
            if (!line)
                return "Insufficient memory for JSONL record";
            s->line = line;
            s->line_cap = cap;
        }
        memcpy(s->line + used, p, n);
        used += n;
        s->begin += n + (lf != NULL);
        if (lf) {
            if (!used)
                continue;
            break;
        }
    }
    if (s->line)
        s->line[used] = 0;
    *length = used;
    return NULL;
}
static const char *next_record(lvp_source *s) {
    const char *p = s->cursor;
    if (s->reader.read) {
        size_t length;
        for (;;) {
            const char *err = read_line(s, &length);
            if (err || !length)
                return err;
            p = s->line;
            while (*p && isspace((unsigned char)*p))
                p++;
            if (*p)
                break;
        }
    }
    while (*p && isspace((unsigned char)*p))
        p++;
    if (!*p) {
        s->cursor = p;
        return NULL;
    }
    const char *end = strchr(p, '\n'), *parsed = NULL;
    size_t n = end ? (size_t)(end - p) : strlen(p);
    if (n > 65536)
        return "JSONL record exceeds 64 KiB";
    /* cJSON uses C strings. Reject encoded NUL before it can truncate a key or value. */
    for (size_t i = 0; i + 1 < n; i++) {
        if (p[i] != '\\')
            continue;
        ++i;
        if (n - i >= 5 && !memcmp(p + i, "u0000", 5))
            return "NUL in JSONL string";
    }
    s->pending = cJSON_ParseWithLengthOpts(p, n, &parsed, 0);
    if (!s->pending)
        return "Invalid JSONL";
    while (parsed < p + n && isspace((unsigned char)*parsed))
        parsed++;
    if (parsed != p + n)
        return "Trailing JSONL content";
    if (!s->reader.read)
        s->cursor = p + n;
    return validate_record(s, s->pending, &s->pending_time);
}
void lvp_source_destroy(lvp_source *s) {
    if (!s)
        return;
    lvp_destroy(s->context);
    free((void *)s->schema.nodes);
    lvp_xml_release_arena(&s->storage);
    free(s->line);
    free(s->replay);
    cJSON_Delete(s->pending);
    free(s);
}
lvp_context *lvp_source_context(lvp_source *s) {
    return s ? s->context : NULL;
}
static int manifest_schema(const char *text, lvp_schema *schema) {
    cJSON *m = cJSON_ParseWithOpts(text, NULL, 1);
    const cJSON *target = cJSON_GetArrayItem(field(m, "targets"), 0);
    const cJSON *w = field(target, "width"), *h = field(target, "height"), *lv = field(m, "lvglVersion"),
                *v = field(m, "formatVersion");
    int ok = cJSON_IsString(lv) && !strcmp(lv->valuestring, "9.5.0") && uint_value(v, 1) &&
             v->valueint == 1 && uint_value(w, 4096) && w->valueint > 0 && uint_value(h, 4096) &&
             h->valueint > 0;
    if (ok) {
        schema->width = (unsigned)w->valueint;
        schema->height = (unsigned)h->valueint;
        schema->version = LVP_FORMAT_VERSION;
    }
    cJSON_Delete(m);
    return ok;
}
static lvp_source *load(const char *manifest, const char *ui, const char *model, const char *replay,
                        lvp_source_reader ui_reader, lvp_source_reader model_reader,
                        lvp_source_reader replay_reader, const lvp_hal *hal, char *error, size_t capacity) {
    builder *b = calloc(1, sizeof(*b));
    lvp_source *volatile s = calloc(1, sizeof(*s));
    if (error && capacity)
        snprintf(error, capacity, "invalid source inputs or insufficient memory");
    if (!b || !s || !manifest || (!ui && !ui_reader.read) || (!model && !model_reader.read)) {
        free(b);
        free(s);
        return NULL;
    }
    b->error = error;
    b->capacity = capacity;
    b->file = "manifest";
    b->line = 1;
    if (setjmp(b->failure)) {
        if (b->parser)
            XML_ParserFree(b->parser);
        free(b->nodes);
        lvp_xml_release_arena(&b->scratch);
        lvp_xml_release_arena(&b->schema);
        free(b);
        lvp_source_destroy(s);
        return NULL;
    }
    if (!manifest_schema(manifest, &b->result))
        lvp_xml_reject(b, "invalid manifest or target dimensions");
    lvp_xml_compile_model(b, lvp_xml_parse_xml(b, "model", model, model_reader));
    lvp_xml_release_arena(&b->scratch);
    lvp_xml_compile_view(b, lvp_xml_parse_xml(b, "dashboard", ui, ui_reader));
    lvp_xml_release_arena(&b->scratch);
    s->storage = b->schema;
    b->schema = (arena){0};
    s->schema = b->result;
    b->nodes = NULL;
    s->context = lvp_create(&s->schema, hal);
    if (!s->context)
        lvp_xml_reject(b, "invalid generated schema or insufficient memory");
    s->cursor = "";
    s->reader = replay_reader;
    if (replay && *replay) {
        size_t n = strlen(replay) + 1;
        s->replay = malloc(n);
        if (!s->replay)
            lvp_xml_reject(b, "insufficient memory for replay");
        s->cursor = memcpy(s->replay, replay, n);
    }
    b->file = "JSONL";
    b->line = 1;
    const char *message = next_record(s);
    if (message)
        lvp_xml_reject(b, message);
    if (error && capacity)
        *error = 0;
    free(b);
    return s;
}
lvp_source *lvp_source_load(const char *manifest, const char *ui, const char *model, const char *replay,
                            const lvp_hal *hal, char *error, size_t capacity) {
    lvp_source_reader empty = {0};
    return load(manifest, ui, model, replay, empty, empty, empty, hal, error, capacity);
}
lvp_source *lvp_source_load_readers(const char *manifest, lvp_source_reader ui, lvp_source_reader model,
                                    lvp_source_reader replay, const lvp_hal *hal, char *error,
                                    size_t capacity) {
    return load(manifest, NULL, NULL, NULL, ui, model, replay, hal, error, capacity);
}
static lvp_result apply_record(lvp_source *s, cJSON *row, uint64_t at) {
    const cJSON *values = field(row, "values"), *times = field(row, "timestamps"),
                *qs = field(row, "qualities");
    lvp_batch_begin(s->context);
    lvp_result result = LVP_OK;
    for (const cJSON *v = values->child; v; v = v->next) {
        unsigned i = (unsigned)lvp_xml_signal_index(&s->schema, v->string);
        const cJSON *t = field(times, v->string);
        uint64_t time = t ? (uint64_t)t->valuedouble : at;
        lvp_quality q = (lvp_quality)quality(field(qs, v->string));
        result =
            cJSON_IsString(v)
                ? lvp_set_string(s->context, i, v->valuestring, time, q)
                : lvp_set_number(s->context, i, cJSON_IsBool(v) ? cJSON_IsTrue(v) : v->valuedouble, time, q);
        if (result != LVP_OK)
            break;
    }
    lvp_batch_end(s->context);
    lvp_tick(s->context, at);
    s->previous = at;
    return result;
}
lvp_result lvp_source_advance(lvp_source *s, uint64_t now) {
    if (!s || now < s->now || !s->cursor)
        return LVP_RANGE;
    while (s->pending && s->pending_time <= now) {
        lvp_result r = apply_record(s, s->pending, s->pending_time);
        cJSON_Delete(s->pending);
        s->pending = NULL;
        if (r != LVP_OK || next_record(s)) {
            s->cursor = NULL;
            return LVP_ERROR;
        }
    }
    s->now = now;
    lvp_tick(s->context, now);
    return LVP_OK;
}
