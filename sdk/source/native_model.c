/* SPDX-License-Identifier: Apache-2.0 */
#include "native_internal.h"
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

int lvp_xml_signal_index(const lvp_schema *schema, const char *name) {
    for (unsigned i = 0; i < schema->signal_count; i++)
        if (!strcmp(schema->signals[i].name, name))
            return (int)i;
    return -1;
}
static double numeric(builder *b, const char *text, double fallback) {
    if (!*text)
        return fallback;
    if (!strcmp(text, "true"))
        return 1;
    if (!strcmp(text, "false"))
        return 0;
    char *end;
    double value = strtod(text, &end);
    if (*end || !isfinite(value))
        lvp_xml_reject(b, "invalid numeric value");
    return value;
}
typedef struct {
    const char *token;
    unsigned precedence, op;
} binary_op;
static const binary_op operators[] = {
    {"||", 1, LVP_OR}, {"&&", 2, LVP_AND}, {"==", 3, LVP_EQ}, {"!=", 3, LVP_NE}, {">=", 4, LVP_GE},
    {"<=", 4, LVP_LE}, {">", 4, LVP_GT},   {"<", 4, LVP_LT},  {"+", 5, LVP_ADD}, {"-", 5, LVP_SUB},
    {"*", 6, LVP_MUL}, {"/", 6, LVP_DIV},  {"%", 6, LVP_MOD}};
typedef struct {
    const char *p;
    lvp_instruction code[LVP_CODE_MAX];
    unsigned count;
} expression;
static void spaces(expression *e) {
    while (isspace((unsigned char)*e->p))
        e->p++;
}
static void emit(builder *b, expression *e, unsigned op, unsigned index, double value) {
    if (e->count == LVP_CODE_MAX)
        lvp_xml_reject(b, "expression is too long");
    e->code[e->count++] = (lvp_instruction){op, index, value};
}
static void parse_expr(builder *b, expression *e, unsigned min_prec, unsigned depth) {
    if (depth > 32)
        lvp_xml_reject(b, "expression is too deeply nested");
    spaces(e);
    if (*e->p == '(') {
        ++e->p;
        parse_expr(b, e, 1, depth + 1);
        spaces(e);
        if (*e->p++ != ')')
            lvp_xml_reject(b, "expected closing parenthesis");
    } else if (*e->p == '!' || *e->p == '-') {
        char sign = *e->p++;
        parse_expr(b, e, 7, depth + 1);
        emit(b, e, sign == '!' ? LVP_NOT : LVP_NEG, 0, 0);
    } else if (isalpha((unsigned char)*e->p) || *e->p == '_') {
        const char *begin = e->p++;
        while (isalnum((unsigned char)*e->p) || *e->p == '_' || *e->p == '.')
            e->p++;
        size_t n = (size_t)(e->p - begin);
        char name[256];
        if (n >= sizeof(name))
            lvp_xml_reject(b, "signal name too long");
        memcpy(name, begin, n);
        name[n] = 0;
        if (!strcmp(name, "true") || !strcmp(name, "false"))
            emit(b, e, LVP_CONST, 0, !strcmp(name, "true"));
        else {
            int i = lvp_xml_signal_index(&b->result, name);
            if (i < 0)
                lvp_xml_reject(b, "unknown expression signal");
            if (b->result.signals[i].type == LVP_STRING)
                lvp_xml_reject(b, "string signal in numeric expression");
            emit(b, e, LVP_LOAD, (unsigned)i, 0);
        }
    } else {
        char *end;
        double v = strtod(e->p, &end);
        if (end == e->p || !isfinite(v))
            lvp_xml_reject(b, "expected expression operand");
        e->p = end;
        emit(b, e, LVP_CONST, 0, v);
    }
    for (;;) {
        spaces(e);
        const binary_op *op = NULL;
        for (size_t i = 0; i < sizeof(operators) / sizeof(*operators); i++) {
            if (!strncmp(e->p, operators[i].token, strlen(operators[i].token))) {
                op = operators + i;
                break;
            }
        }
        if (!op || op->precedence < min_prec)
            return;
        e->p += strlen(op->token);
        if (op->op == LVP_AND || op->op == LVP_OR) {
            unsigned branch = e->count;
            emit(b, e, LVP_JUMP_FALSE, 0, 0);
            if (op->op == LVP_OR) {
                emit(b, e, LVP_CONST, 0, 1);
                emit(b, e, LVP_JUMP, 0, 0);
                e->code[branch].signal = 2;
            }
            parse_expr(b, e, op->precedence + 1, depth + 1);
            emit(b, e, LVP_NOT, 0, 0);
            emit(b, e, LVP_NOT, 0, 0);
            if (op->op == LVP_AND) {
                emit(b, e, LVP_JUMP, 1, 0);
                e->code[branch].signal = e->count - branch - 1;
                emit(b, e, LVP_CONST, 0, 0);
            } else
                e->code[branch + 2].signal = e->count - branch - 3;
        } else {
            parse_expr(b, e, op->precedence + 1, depth + 1);
            emit(b, e, op->op, 0, 0);
        }
    }
}
void lvp_xml_compile_model(builder *b, element *root) {
    if (strcmp(root->tag, "model") || strcmp(lvp_xml_attr(root, "version"), "1"))
        lvp_xml_reject(b, "expected model version 1");
    lvp_xml_check_attrs(b, root, "version");
    unsigned ns = 0, nc = 0;
    for (element *e = root->child; e; e = e->next) {
        b->line = e->line;
        if (!strcmp(e->tag, "signal") || !strcmp(e->tag, "computed"))
            ns++;
        else if (!strcmp(e->tag, "command"))
            nc++;
        else
            lvp_xml_reject(b, "unsupported native model element");
        lvp_xml_check_attrs(b, e,
                            !strcmp(e->tag, "command") ? "name target value"
                            : !strcmp(e->tag, "signal")
                                ? "name type unit initial timeoutMs choices"
                                : "name type unit initial timeoutMs choices expression");
        if (e->child)
            lvp_xml_reject(b, "unexpected nested model element");
    }
    if (ns > LVP_SIGNAL_MAX || nc > 256)
        lvp_xml_reject(b, "model limit exceeded");
    lvp_signal_def *signals = lvp_xml_reserve(b, &b->schema, ns * sizeof(*signals));
    uint32_t *order = lvp_xml_reserve(b, &b->schema, ns * sizeof(*order));
    lvp_command_def *commands = lvp_xml_reserve(b, &b->schema, nc * sizeof(*commands));
    b->result.signals = signals;
    b->result.evaluation_order = order;
    b->result.commands = commands;
    for (element *e = root->child; e; e = e->next) {
        b->line = e->line;
        if (!strcmp(e->tag, "command"))
            continue;
        const char *name = lvp_xml_attr(e, "name"), *type = lvp_xml_attr(e, "type");
        if (!*name || lvp_xml_signal_index(&b->result, name) >= 0)
            lvp_xml_reject(b, "missing or duplicate signal name");
        lvp_signal_def *s = signals + b->result.signal_count++;
        s->name = lvp_xml_copy_text(b, &b->schema, name);
        if (!*type || !strcmp(type, "number"))
            s->type = LVP_NUMBER;
        else if (!strcmp(type, "integer"))
            s->type = LVP_INTEGER;
        else if (!strcmp(type, "boolean"))
            s->type = LVP_BOOLEAN;
        else if (!strcmp(type, "enum")) {
            s->type = LVP_ENUM;
            const char *raw = lvp_xml_attr(e, "choices");
            size_t length = strlen(raw) + 1;
            char *choices = memcpy(lvp_xml_reserve(b, &b->schema, length), raw, length);
            unsigned count = 1;
            for (char *p = choices; *p; p++)
                if (*p == '|')
                    count++;
            if (count > 256)
                lvp_xml_reject(b, "too many enum choices");
            const char **names = lvp_xml_reserve(b, &b->schema, count * sizeof(*names));
            for (char *p = choices; p;) {
                char *next = strchr(p, '|');
                if (next)
                    *next++ = 0;
                if (*p)
                    names[s->choice_count++] = p;
                p = next;
            }
            if (!s->choice_count)
                lvp_xml_reject(b, "expected enum choices");
            s->choices = names;
        } else if (!strcmp(type, "string"))
            s->type = LVP_STRING;
        else
            lvp_xml_reject(b, "unsupported signal type");
        s->unit = lvp_xml_copy_text(b, &b->schema, lvp_xml_attr(e, "unit"));
        const char *initial = lvp_xml_attr(e, "initial");
        s->text = s->type == LVP_STRING ? lvp_xml_copy_text(b, &b->schema, initial) : "";
        if (s->type != LVP_STRING)
            s->initial = numeric(b, initial, 0);
        double timeout = numeric(b, lvp_xml_attr(e, "timeoutMs"), 0);
        if (timeout < 0 || timeout > UINT32_MAX || floor(timeout) != timeout)
            lvp_xml_reject(b, "invalid timeout");
        s->timeout_ms = (uint32_t)timeout;
    }
    unsigned i = 0;
    expression *expr = NULL;
    for (element *e = root->child; e; e = e->next) {
        b->line = e->line;
        if (!strcmp(e->tag, "command")) {
            lvp_command_def *c = commands + b->result.command_count++;
            if (!*lvp_xml_attr(e, "name"))
                lvp_xml_reject(b, "missing command name");
            for (unsigned j = 0; j + 1 < b->result.command_count; j++)
                if (!strcmp(commands[j].name, lvp_xml_attr(e, "name")))
                    lvp_xml_reject(b, "duplicate command name");
            c->name = lvp_xml_copy_text(b, &b->schema, lvp_xml_attr(e, "name"));
            c->signal = -1;
            if (*lvp_xml_attr(e, "target")) {
                c->signal = lvp_xml_signal_index(&b->result, lvp_xml_attr(e, "target"));
                if (c->signal < 0)
                    lvp_xml_reject(b, "unknown command target");
            }
            c->value = numeric(b, lvp_xml_attr(e, "value"), 0);
        } else {
            if (!strcmp(e->tag, "computed")) {
                if (!expr)
                    expr = lvp_xml_reserve(b, &b->scratch, sizeof(*expr));
                if (signals[i].type == LVP_STRING)
                    lvp_xml_reject(b, "computed strings are unsupported");
                expr->count = 0;
                expr->p = lvp_xml_attr(e, "expression");
                parse_expr(b, expr, 1, 0);
                if (*expr->p)
                    lvp_xml_reject(b, "unsupported expression operator");
                size_t bytes = expr->count * sizeof(*expr->code);
                signals[i].code = memcpy(lvp_xml_reserve(b, &b->schema, bytes), expr->code, bytes);
                signals[i].code_count = expr->count;
            }
            ++i;
        }
    }
    unsigned sorted = 0;
    unsigned char seen[LVP_SIGNAL_MAX] = {0};
    while (sorted < ns) {
        unsigned previous = sorted;
        for (i = 0; i < ns; i++) {
            if (seen[i])
                continue;
            unsigned j = 0;
            for (; j < signals[i].code_count; j++) {
                lvp_instruction ins = signals[i].code[j];
                if (ins.op == LVP_LOAD && !seen[ins.signal])
                    break;
            }
            if (j == signals[i].code_count) {
                order[sorted++] = i;
                seen[i] = 1;
            }
        }
        if (previous == sorted)
            lvp_xml_reject(b, "cyclic computed signals");
    }
}
