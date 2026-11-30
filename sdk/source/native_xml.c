/* SPDX-License-Identifier: Apache-2.0 */
#include "native_internal.h"
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t parser_line(XML_Parser parser) {
#if XML_MAJOR_VERSION > 2 || (XML_MAJOR_VERSION == 2 && XML_MINOR_VERSION >= 11)
    return XML_GetCurrentLineNumber64(parser);
#else
    return XML_GetCurrentLineNumber(parser);
#endif
}
union alignment {
    void *ptr;
    double number;
    uint64_t integer;
};
struct block {
    block *next;
    size_t used, capacity;
    union alignment data[];
};
void lvp_xml_reject(builder *b, const char *reason) {
    if (b->error && b->capacity)
        snprintf(b->error, b->capacity, "%s:%u: %s", b->file, b->line, reason);
    if (b->callback_active)
        longjmp(b->callback_failure, 1);
    longjmp(b->failure, 1);
}
void *lvp_xml_reserve(builder *b, arena *a, size_t size) {
    const size_t align = sizeof(union alignment);
    size = (size + align - 1) / align * align;
    block *p = a->head;
    if (!p || size > p->capacity - p->used) {
        size_t capacity = size > 2048 ? size : 2048;
        if (a->reserved + capacity > 2u * 1024u * 1024u)
            lvp_xml_reject(b, "XML arena limit exceeded");
        p = calloc(1, sizeof(*p) + capacity);
        if (!p)
            lvp_xml_reject(b, "out of memory");
        p->next = a->head;
        p->capacity = capacity;
        a->head = p;
        a->reserved += capacity;
    }
    void *result = (char *)p->data + p->used;
    p->used += size;
    return result;
}
void lvp_xml_release_arena(arena *a) {
    while (a->head) {
        block *next = a->head->next;
        free(a->head);
        a->head = next;
    }
    a->reserved = 0;
}
const char *lvp_xml_copy_text(builder *b, arena *a, const char *s) {
    size_t n = strlen(s) + 1;
    if (n > 4097)
        lvp_xml_reject(b, "attribute exceeds 4096 bytes");
    return memcpy(lvp_xml_reserve(b, a, n), s, n);
}
const char *lvp_xml_attr(const element *e, const char *key) {
    for (const char **p = e->attrs; *p; p += 2)
        if (!strcmp(*p, key))
            return p[1];
    return "";
}
/* Allowed names are separated by spaces; keys are compared as whole tokens. */
void lvp_xml_check_attrs(builder *b, const element *e, const char *allowed) {
    b->line = e->line;
    for (const char **a = e->attrs; *a; a += 2) {
        const char *p = allowed;
        size_t n = strlen(*a);
        for (;;) {
            p += strspn(p, " ");
            if (!*p)
                lvp_xml_reject(b, "unsupported attribute on XML element");
            size_t k = strcspn(p, " ");
            if (k == n && !memcmp(*a, p, n))
                break;
            p += k;
        }
    }
}
/* Callbacks must return normally to Expat, including on allocation failure. */
static void start_element(builder *b, const char *tag, const char **attrs) {
    b->line = (unsigned)parser_line(b->parser);
    if (b->depth >= 64 || ++b->elements > 4096)
        lvp_xml_reject(b, "XML nesting or element limit exceeded");
    element *e = lvp_xml_reserve(b, &b->scratch, sizeof(*e));
    e->tag = lvp_xml_copy_text(b, &b->scratch, tag);
    e->line = b->line;
    unsigned n = 0;
    while (attrs[n])
        ++n;
    if (n > 128)
        lvp_xml_reject(b, "too many attributes");
    e->attrs = lvp_xml_reserve(b, &b->scratch, (n + 1) * sizeof(char *));
    for (unsigned i = 0; i < n; i++)
        e->attrs[i] = lvp_xml_copy_text(b, &b->scratch, attrs[i]);
    if (b->depth) {
        element *parent = b->stack[b->depth - 1];
        if (parent->last)
            parent->last->next = e;
        else
            parent->child = e;
        parent->last = e;
    } else
        b->root = e;
    b->stack[b->depth++] = e;
}
static void XMLCALL start(void *user, const char *tag, const char **attrs) {
    builder *b = user;
    b->callback_active = 1;
    if (setjmp(b->callback_failure) == 0)
        start_element(b, tag, attrs);
    else {
        b->aborted = 1;
        XML_StopParser(b->parser, XML_FALSE);
    }
    b->callback_active = 0;
}
static void abort_xml(builder *b, const char *reason) {
    b->aborted = 1;
    if (b->error && b->capacity)
        snprintf(b->error, b->capacity, "%s:%lu: %s", b->file, (unsigned long)parser_line(b->parser), reason);
    XML_StopParser(b->parser, XML_FALSE);
}
static void XMLCALL end(void *user, const char *tag) {
    (void)tag;
    builder *b = user;
    if (!b->aborted)
        b->depth--;
}
static void XMLCALL text_data(void *user, const char *s, int size) {
    for (int i = 0; i < size; i++)
        if (!isspace((unsigned char)s[i])) {
            abort_xml(user, "inline text is unsupported");
            return;
        }
}
static void XMLCALL doctype(void *user, const char *name, const char *sys, const char *pub, int subset) {
    (void)name;
    (void)sys;
    (void)pub;
    (void)subset;
    abort_xml(user, "DOCTYPE is unsupported");
}
element *lvp_xml_parse_xml(builder *b, const char *file, const char *xml, lvp_source_reader reader) {
    b->file = file;
    b->line = 1;
    b->root = NULL;
    b->elements = 0;
    b->depth = 0;
    size_t n = xml ? strlen(xml) : 0;
    if (n > 8u * 1024u * 1024u)
        lvp_xml_reject(b, "XML input too large");
    b->parser = XML_ParserCreate("UTF-8");
    if (!b->parser)
        lvp_xml_reject(b, "could not allocate XML parser");
    XML_SetUserData(b->parser, b);
    XML_SetElementHandler(b->parser, start, end);
    XML_SetCharacterDataHandler(b->parser, text_data);
    XML_SetStartDoctypeDeclHandler(b->parser, doctype);
    enum XML_Status status;
    if (reader.read) {
        size_t total = 0;
        int count;
        do {
            void *buffer = XML_GetBuffer(b->parser, 2048);
            if (!buffer)
                lvp_xml_reject(b, "XML parser allocation failed");
            count = reader.read(reader.user, buffer, 2048);
            if (count < 0 || count > 2048)
                lvp_xml_reject(b, "XML reader failed");
            total += (size_t)count;
            if (total > 8u * 1024u * 1024u)
                lvp_xml_reject(b, "XML input too large");
            status = XML_ParseBuffer(b->parser, count, count == 0);
        } while (count && status == XML_STATUS_OK);
    } else
        status = XML_Parse(b->parser, xml, (int)n, XML_TRUE);
    if (b->aborted)
        longjmp(b->failure, 1);
    if (status != XML_STATUS_OK) {
        b->line = (unsigned)parser_line(b->parser);
        lvp_xml_reject(b, XML_ErrorString(XML_GetErrorCode(b->parser)));
    }
    XML_ParserFree(b->parser);
    b->parser = NULL;
    return b->root;
}
