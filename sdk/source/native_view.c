/* SPDX-License-Identifier: Apache-2.0 */
#include "native_internal.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const widgets[] = {"panel", "text",   "button", "bar", "slider",
                                      "arc",   "switch", "image",  NULL};
static const char *const properties[] = {
    "x",         "y",           "width",    "height",    "bg",    "color",
    "radius",    "padding",     "gap",      "direction", "align", "fontSize",
    "textAlign", "text",        "min",      "max",       "value", "hidden",
    "border",    "borderColor", "opacity",  "bgOpacity", "grow",  "src",
    "navigate",  "startAngle",  "endAngle", "font",      "bgEnd", "gradientDirection",
    "clip",      "scroll",      NULL};
static const char *const bindings[] = {"text",       "value",    "checked",   "hidden",  "color",
                                       "quality",    "x",        "y",         "width",   "height",
                                       "rotation",   "scaleX",   "scaleY",    "opacity", "bg",
                                       "startAngle", "endAngle", "lineWidth", NULL};
static int lookup(const char *const *names, const char *key) {
    for (int i = 0; names[i]; i++)
        if (!strcmp(names[i], key))
            return i;
    return -1;
}
typedef struct {
    element *definition, *use;
    const char *prefix;
} instance;
static const char *value(builder *b, const instance *inst, const char *s) {
    if (!strstr(s, "${"))
        return s;
    size_t n = strlen(s);
    if (!inst || strncmp(s, "${", 2) || n < 4 || s[n - 1] != '}')
        lvp_xml_reject(b, "expected whole component parameter");
    for (element *p = inst->definition->child; p; p = p->next) {
        const char *name = lvp_xml_attr(p, "name");
        if (!strcmp(p->tag, "param") && strlen(name) == n - 3 && !strncmp(s + 2, name, n - 3)) {
            for (const char **a = inst->use->attrs; *a; a += 2)
                if (!strcmp(*a, name))
                    return a[1];
            for (const char **a = p->attrs; *a; a += 2)
                if (!strcmp(*a, "default"))
                    return a[1];
            lvp_xml_reject(b, "missing component parameter");
        }
    }
    lvp_xml_reject(b, "unknown component parameter");
    return NULL;
}
static const char *join(builder *b, const char *first, const char *second) {
    size_t a = strlen(first), c = strlen(second);
    if (a + c > 254)
        lvp_xml_reject(b, "expanded node id too long");
    char *out = lvp_xml_reserve(b, &b->schema, a + c + 2);
    memcpy(out, first, a);
    out[a] = '.';
    memcpy(out + a + 1, second, c + 1);
    return out;
}
static void put_prop(builder *b, lvp_property *props, uint32_t *count, const char *key, const char *v) {
    int property = lookup(properties, key);
    if (property < 0)
        lvp_xml_reject(b, "unsupported native widget property");
    if (!strcmp(key, "bg") || !strcmp(key, "color") || !strcmp(key, "borderColor") || !strcmp(key, "bgEnd")) {
        if (strlen(v) != 7 || *v != '#' || strspn(v + 1, "0123456789abcdefABCDEF") != 6)
            lvp_xml_reject(b, "expected #RRGGBB");
    } else if (!strcmp(key, "width") || !strcmp(key, "height")) {
        if (strcmp(v, "content")) {
            char *end;
            long width = strtol(v, &end, 10);
            if (!isdigit((unsigned char)*v) || width < 0 || width > 4096 ||
                (*end && (strcmp(end, "%") || width > 100)))
                lvp_xml_reject(b, "invalid widget size");
        }
    } else if (!strcmp(key, "src")) {
        size_t len = strlen(v);
        if (strncmp(v, "A:", 2) || len < 7 || strcmp(v + len - 4, ".png") || strstr(v, "..") ||
            strspn(v + 2, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_./-") != len - 2)
            lvp_xml_reject(b, "invalid image path");
    } else if (!strcmp(key, "scroll")) {
        if (strcmp(v, "none") && strcmp(v, "vertical"))
            lvp_xml_reject(b, "invalid scroll direction");
    } else if (!strcmp(key, "gradientDirection")) {
        if (strcmp(v, "horizontal") && strcmp(v, "vertical"))
            lvp_xml_reject(b, "invalid gradient direction");
    } else if (!strcmp(key, "hidden") || !strcmp(key, "clip")) {
        if (strcmp(v, "true") && strcmp(v, "false"))
            lvp_xml_reject(b, "expected boolean property");
    } else if (!strcmp(key, "direction")) {
        if (strcmp(v, "row") && strcmp(v, "column"))
            lvp_xml_reject(b, "invalid layout direction");
    } else if (strcmp(key, "text") && strcmp(key, "font") && strcmp(key, "align") &&
               strcmp(key, "textAlign") && strcmp(key, "navigate")) {
        char *end;
        long number = strtol(v, &end, 10);
        if (end == v || *end || number < -32767 || number > 32767)
            lvp_xml_reject(b, "invalid integer property");
    }
    unsigned i = 0;
    while (i < *count && strcmp(props[i].name, key))
        ++i;
    if (i == *count) {
        if (i >= 64)
            lvp_xml_reject(b, "too many widget properties");
        props[i].name = properties[property];
        ++*count;
    }
    props[i].value = lvp_xml_copy_text(b, &b->schema, v);
}
typedef struct declaration {
    struct declaration *next;
    const char *name;
    element *xml;
    lvp_property *properties;
    uint32_t count;
} declaration;
enum { bucket_count = 64 };
typedef struct {
    declaration *styles[bucket_count], *components[bucket_count];
} registry;
static unsigned bucket(const char *key, size_t size) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < size; i++)
        h = (h ^ (unsigned char)key[i]) * 16777619u;
    return h % bucket_count;
}
static declaration *find_decl(declaration **table, const char *name, size_t len) {
    for (declaration *d = table[bucket(name, len)]; d; d = d->next)
        if (strlen(d->name) == len && !memcmp(d->name, name, len))
            return d;
    return NULL;
}
static declaration *register_decl(builder *b, declaration **table, element *e) {
    b->line = e->line;
    const char *name = lvp_xml_attr(e, "name");
    size_t len = strlen(name);
    if (!len || find_decl(table, name, len))
        lvp_xml_reject(b, "missing or duplicate declaration name");
    unsigned i = bucket(name, len);
    declaration *d = lvp_xml_reserve(b, &b->scratch, sizeof(*d));
    d->next = table[i];
    table[i] = d;
    d->name = name;
    d->xml = e;
    return d;
}
static void read_declarations(builder *b, registry *reg, element *root) {
    for (element *e = root->child; e; e = e->next) {
        if (!strcmp(e->tag, "component")) {
            lvp_xml_check_attrs(b, e, "name");
            register_decl(b, reg->components, e);
        } else if (!strcmp(e->tag, "styles")) {
            lvp_xml_check_attrs(b, e, "");
            for (element *style = e->child; style; style = style->next) {
                b->line = style->line;
                if (strcmp(style->tag, "style") || style->child)
                    lvp_xml_reject(b, "expected a style definition");
                declaration *d = register_decl(b, reg->styles, style);
                lvp_property props[64];
                for (const char **a = style->attrs; *a; a += 2)
                    if (strcmp(*a, "name"))
                        put_prop(b, props, &d->count, *a, a[1]);
                size_t n = d->count * sizeof(*props);
                if (n)
                    d->properties = memcpy(lvp_xml_reserve(b, &b->scratch, n), props, n);
            }
        }
    }
}
static void apply_props(builder *b, registry *reg, element *e, const instance *inst, lvp_node_def *n) {
    lvp_property props[64];
    const char *style = value(b, inst, lvp_xml_attr(e, "style"));
    while (*style) {
        style += strspn(style, " ");
        if (!*style)
            break;
        size_t len = strcspn(style, " ");
        declaration *d = find_decl(reg->styles, style, len);
        if (!d)
            lvp_xml_reject(b, "unknown style");
        for (unsigned j = 0; j < d->count; j++) {
            unsigned k = 0;
            while (k < n->property_count && props[k].name != d->properties[j].name)
                k++;
            if (k == n->property_count)
                n->property_count++;
            props[k] = d->properties[j];
        }
        style += len;
    }
    for (const char **a = e->attrs; *a; a += 2)
        if (strcmp(*a, "id") && strcmp(*a, "style"))
            put_prop(b, props, &n->property_count, *a, value(b, inst, a[1]));
    size_t size = n->property_count * sizeof(*props);
    if (size)
        n->properties = memcpy(lvp_xml_reserve(b, &b->schema, size), props, size);
}
static void build_node(builder *b, registry *reg, element *e, int parent, const instance *inst,
                       unsigned index, unsigned depth) {
    b->line = e->line;
    if (depth >= 48)
        lvp_xml_reject(b, "widget depth limit exceeded");
    const char *id = value(b, inst, lvp_xml_attr(e, "id"));
    if (!strcmp(e->tag, "use")) {
        if (inst)
            lvp_xml_reject(b, "nested component use is unsupported");
        const char *name = lvp_xml_attr(e, "component");
        declaration *d = find_decl(reg->components, name, strlen(name));
        if (d) {
            element *c = d->xml;
            if (!*id || e->child)
                lvp_xml_reject(b, "native component use needs an id and no children");
            instance child = {c, e, join(b, parent < 0 ? "page" : b->nodes[parent].id, id)};
            unsigned k = 0;
            for (element *v = c->child; v; v = v->next)
                if (strcmp(v->tag, "param"))
                    build_node(b, reg, v, parent, &child, k++, depth + 1);
            return;
        }
        lvp_xml_reject(b, "unknown component");
    }
    int kind = parent < 0 && !strcmp(e->tag, "page") ? 0 : lookup(widgets, e->tag);
    if (kind < 0)
        lvp_xml_reject(b, "unsupported native widget or directive");
    unsigned i = b->result.node_count;
    if (i == LVP_NODE_MAX)
        lvp_xml_reject(b, "node limit exceeded");
    if (i == b->node_capacity) {
        size_t capacity = i ? 2 * i : 16;
        void *nodes = realloc(b->nodes, capacity * sizeof(*b->nodes));
        if (!nodes)
            lvp_xml_reject(b, "out of memory");
        b->nodes = nodes;
        b->node_capacity = capacity;
    }
    lvp_node_def *n = &b->nodes[i];
    *n = (lvp_node_def){0};
    n->kind = kind;
    n->parent = parent;
    n->command = "";
    if (*id)
        n->id = inst ? join(b, inst->prefix, id) : lvp_xml_copy_text(b, &b->schema, id);
    else {
        char suffix[64];
        snprintf(suffix, sizeof(suffix), "%s%u", e->tag, index);
        n->id = join(b, inst ? inst->prefix : (parent < 0 ? "page" : b->nodes[parent].id), suffix);
    }
    uint32_t hash = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)n->id; *p; p++)
        hash = (hash ^ *p) * 16777619u;
    unsigned slot = hash % (2 * LVP_NODE_MAX);
    while (b->ids[slot]) {
        if (!strcmp(b->ids[slot], n->id))
            lvp_xml_reject(b, "duplicate node id");
        slot = (slot + 1) % (2 * LVP_NODE_MAX);
    }
    b->ids[slot] = n->id;
    b->result.node_count++;
    apply_props(b, reg, e, inst, n);
    unsigned nb = 0;
    for (element *c = e->child; c; c = c->next)
        if (!strcmp(c->tag, "bind"))
            nb++;
    lvp_binding_def *defs = nb ? lvp_xml_reserve(b, &b->schema, nb * sizeof(*defs)) : NULL;
    n->bindings = defs;
    for (element *c = e->child; c; c = c->next) {
        b->line = c->line;
        if (!strcmp(c->tag, "bind")) {
            lvp_xml_check_attrs(b, c, "property signal direction format");
            if (c->child)
                lvp_xml_reject(b, "unexpected binding child");
            int prop = lookup(bindings, lvp_xml_attr(c, "property"));
            int sig = lvp_xml_signal_index(&b->result, value(b, inst, lvp_xml_attr(c, "signal")));
            if (prop < 0 || sig < 0)
                lvp_xml_reject(b, "unknown binding property or signal");
            const char *dir = lvp_xml_attr(c, "direction");
            if (*dir && strcmp(dir, "one-way") && strcmp(dir, "two-way"))
                lvp_xml_reject(b, "invalid binding direction");
            for (unsigned j = 0; j < n->binding_count; j++)
                if (defs[j].property == (unsigned)prop)
                    lvp_xml_reject(b, "duplicate binding property");
            if (!strcmp(dir, "two-way") &&
                (b->result.signals[sig].code_count ||
                 !((kind == 4 && prop == LVP_BIND_VALUE) || (kind == 6 && prop == LVP_BIND_CHECKED))))
                lvp_xml_reject(b, "unsupported two-way binding");
            defs[n->binding_count++] = (lvp_binding_def){
                (unsigned)prop, (unsigned)sig, !strcmp(dir, "two-way"),
                lvp_xml_copy_text(b, &b->schema, value(b, inst, lvp_xml_attr(c, "format")))};
        } else if (!strcmp(c->tag, "on")) {
            lvp_xml_check_attrs(b, c, "event command");
            if (c->child || kind != 2 || *n->command)
                lvp_xml_reject(b, "expected a single button event");
            const char *cmd = value(b, inst, lvp_xml_attr(c, "command"));
            unsigned j = 0;
            while (j < b->result.command_count && strcmp(cmd, b->result.commands[j].name))
                ++j;
            if (j == b->result.command_count || strcmp(lvp_xml_attr(c, "event"), "click") ||
                *lvp_xml_attr(c, "argument") || *lvp_xml_attr(c, "argumentSignal"))
                lvp_xml_reject(b, "unsupported command binding");
            n->command = lvp_xml_copy_text(b, &b->schema, cmd);
        }
    }
    instance nested;
    if (inst) {
        nested = *inst;
        nested.prefix = n->id;
        inst = &nested;
    }
    unsigned k = 0;
    for (element *c = e->child; c; c = c->next)
        if (strcmp(c->tag, "bind") && strcmp(c->tag, "on"))
            build_node(b, reg, c, (int)i, inst, k++, depth + 1);
}
void lvp_xml_compile_view(builder *b, element *root) {
    if (strcmp(root->tag, "dashboard") || strcmp(lvp_xml_attr(root, "version"), "1"))
        lvp_xml_reject(b, "expected dashboard version 1");
    lvp_xml_check_attrs(b, root, "version start");
    registry *reg = lvp_xml_reserve(b, &b->scratch, sizeof(*reg));
    read_declarations(b, reg, root);
    unsigned pages = 0;
    for (element *e = root->child; e; e = e->next) {
        if (!strcmp(e->tag, "page"))
            build_node(b, reg, e, -1, NULL, pages++, 0);
        else if (strcmp(e->tag, "styles") && strcmp(e->tag, "component")) {
            b->line = e->line;
            lvp_xml_reject(b, "unsupported dashboard section");
        }
    }
    if (!pages)
        lvp_xml_reject(b, "expected a page");
    const char *start = lvp_xml_attr(root, "start");
    b->result.initial_page = *start ? lvp_xml_copy_text(b, &b->schema, start) : b->nodes[0].id;
    int start_found = 0;
    for (unsigned i = 0; i < b->result.node_count; i++) {
        const lvp_node_def *node = &b->nodes[i];
        if (node->parent < 0 && !strcmp(node->id, b->result.initial_page))
            start_found = 1;
        for (unsigned j = 0; j < node->property_count; j++) {
            const lvp_property *prop = &node->properties[j];
            if (strcmp(prop->name, "navigate"))
                continue;
            unsigned k = 0;
            while (k < b->result.node_count &&
                   (b->nodes[k].parent >= 0 || strcmp(b->nodes[k].id, prop->value)))
                k++;
            if (k == b->result.node_count)
                lvp_xml_reject(b, "unknown navigation page");
        }
    }
    if (!start_found)
        lvp_xml_reject(b, "unknown start page");
    b->result.nodes = b->nodes;
}
