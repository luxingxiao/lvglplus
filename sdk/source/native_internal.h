/* SPDX-License-Identifier: Apache-2.0 */
#ifndef LVP_NATIVE_INTERNAL_H
#define LVP_NATIVE_INTERNAL_H
#include "cJSON.h"
#include "lvglplus_source_native.h"
#include <expat.h>
#include <setjmp.h>

typedef struct block block;
typedef struct {
    block *head;
    size_t reserved;
} arena;
typedef struct element {
    const char *tag;
    const char **attrs;
    unsigned line;
    struct element *child, *last, *next;
} element;

typedef struct {
    jmp_buf failure, callback_failure;
    int callback_active, aborted;
    const char *ids[2 * LVP_NODE_MAX];
    arena scratch, schema;
    XML_Parser parser;
    element *stack[64], *root;
    unsigned depth, elements, line;
    const char *file;
    char *error;
    size_t capacity;
    lvp_schema result;
    lvp_node_def *nodes;
    size_t node_capacity;
} builder;
void lvp_xml_reject(builder *b, const char *reason);
void *lvp_xml_reserve(builder *b, arena *a, size_t size);
const char *lvp_xml_copy_text(builder *b, arena *a, const char *text);
void lvp_xml_release_arena(arena *a);
const char *lvp_xml_attr(const element *e, const char *key);
element *lvp_xml_parse_xml(builder *b, const char *file, const char *xml, lvp_source_reader reader);
void lvp_xml_check_attrs(builder *b, const element *e, const char *allowed);
void lvp_xml_compile_model(builder *b, element *root);
void lvp_xml_compile_view(builder *b, element *root);
int lvp_xml_signal_index(const lvp_schema *schema, const char *name);
#endif
