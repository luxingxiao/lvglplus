/* SPDX-License-Identifier: Apache-2.0 */
#include "lvglplus_source.h"
#include "quickjs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char engine[] = {
#include "source_engine.inc"
};

struct lvp_source {
    JSRuntime *runtime;
    JSContext *js;
    lvp_package *package;
    lvp_context *model;
    uint64_t time;
    int batching;
};

static JSValue write_signal(JSContext *js, JSValueConst self, int argc, JSValueConst *args) {
    lvp_source *source = JS_GetContextOpaque(js);
    uint32_t index, quality;
    int64_t time;
    lvp_result result;
    (void)self;
    if (argc != 4 || JS_ToUint32(js, &index, args[0]) || JS_ToInt64(js, &time, args[2]) ||
        JS_ToUint32(js, &quality, args[3]))
        return JS_EXCEPTION;
    if (JS_IsString(args[1])) {
        const char *value = JS_ToCString(js, args[1]);
        if (!value)
            return JS_EXCEPTION;
        result = lvp_set_string(source->model, index, value, time, (lvp_quality)quality);
        JS_FreeCString(js, value);
    } else {
        double value;
        if (JS_ToFloat64(js, &value, args[1]))
            return JS_EXCEPTION;
        result = lvp_set_number(source->model, index, value, time, (lvp_quality)quality);
    }
    return result == LVP_OK ? JS_UNDEFINED : JS_ThrowTypeError(js, "Rejected replay update");
}
static JSValue begin_frame(JSContext *js, JSValueConst self, int argc, JSValueConst *args) {
    lvp_source *source = JS_GetContextOpaque(js);
    (void)self;
    (void)argc;
    (void)args;
    lvp_batch_begin(source->model);
    source->batching = 1;
    return JS_UNDEFINED;
}
static JSValue finish_frame(JSContext *js, JSValueConst self, int argc, JSValueConst *args) {
    lvp_source *source = JS_GetContextOpaque(js);
    int64_t time;
    (void)self;
    if (argc != 1 || JS_ToInt64(js, &time, args[0]))
        return JS_EXCEPTION;
    lvp_batch_end(source->model);
    source->batching = 0;
    lvp_tick(source->model, time);
    return JS_UNDEFINED;
}
void lvp_source_destroy(lvp_source *source) {
    if (!source)
        return;
    if (source->model)
        lvp_destroy(source->model);
    if (source->package)
        lvp_package_free(source->package);
    if (source->js)
        JS_FreeContext(source->js);
    if (source->runtime)
        JS_FreeRuntime(source->runtime);
    free(source);
}
static JSValue invoke(JSContext *js, const char *name, int argc, JSValue *args) {
    JSValue global = JS_GetGlobalObject(js);
    JSValue fn = JS_GetPropertyStr(js, global, name);
    JSValue result = JS_Call(js, fn, global, argc, args);
    JS_FreeValue(js, fn);
    JS_FreeValue(js, global);
    return result;
}
lvp_source *lvp_source_load(const char *manifest, const char *ui, const char *model, const char *replay,
                            const lvp_hal *hal, char *error, size_t capacity) {
    lvp_source *source = calloc(1, sizeof(*source));
    JSContext *js;
    JSValue global, result, args[4];
    size_t size;
    uint8_t *bytes;
    int i;
    if (error && capacity)
        snprintf(error, capacity, "Source initialization failed");
    if (!manifest || !ui || !model || !source || !(source->runtime = JS_NewRuntime()))
        goto fail;
    JS_SetMemoryLimit(source->runtime, 32u * 1024u * 1024u);
    js = source->js = JS_NewContext(source->runtime);
    if (!js)
        goto fail;
    JS_SetContextOpaque(js, source);
    global = JS_GetGlobalObject(js);
    JS_SetPropertyStr(js, global, "writeSignal", JS_NewCFunction(js, write_signal, "writeSignal", 4));
    JS_SetPropertyStr(js, global, "beginFrame", JS_NewCFunction(js, begin_frame, "beginFrame", 0));
    JS_SetPropertyStr(js, global, "finishFrame", JS_NewCFunction(js, finish_frame, "finishFrame", 1));
    JS_FreeValue(js, global);
    result = JS_Eval(js, engine, sizeof(engine) - 1, "lvglplus-engine", JS_EVAL_TYPE_GLOBAL);
    if (!JS_IsException(result)) {
        JS_FreeValue(js, result);
        const char *inputs[] = {manifest, ui, model, replay ? replay : ""};
        for (i = 0; i < 4; ++i) {
            args[i] = JS_NewString(js, inputs[i]);
            if (JS_IsException(args[i]))
                break;
        }
        result = i == 4 ? invoke(js, "loadSource", 4, args) : JS_EXCEPTION;
        while (i)
            JS_FreeValue(js, args[--i]);
    }
    if (JS_IsException(result)) {
        JSValue exception = JS_GetException(js);
        const char *message = JS_ToCString(js, exception);
        if (error && capacity && message)
            snprintf(error, capacity, "%s", message);
        JS_FreeCString(js, message);
        JS_FreeValue(js, exception);
        goto fail;
    }
    bytes = JS_GetArrayBuffer(js, &size, result);
    if (bytes)
        source->package = lvp_package_load(bytes, size, error, capacity);
    JS_FreeValue(js, result);
    if (!source->package)
        goto fail;
    source->model = lvp_create(lvp_package_schema(source->package), hal);
    if (!source->model)
        goto fail;
    return source;
fail:
    lvp_source_destroy(source);
    return NULL;
}
lvp_context *lvp_source_context(lvp_source *source) {
    return source ? source->model : NULL;
}
lvp_result lvp_source_advance(lvp_source *source, uint64_t now) {
    if (!source || now < source->time || now > 9007199254740991ULL)
        return LVP_RANGE;
    JSValue time = JS_NewInt64(source->js, (int64_t)now);
    JSValue result = invoke(source->js, "advanceReplay", 1, &time);
    int failed = JS_IsException(result);
    JS_FreeValue(source->js, result);
    JS_FreeValue(source->js, time);
    if (source->batching) {
        lvp_batch_end(source->model);
        source->batching = 0;
    }
    if (failed)
        return LVP_ERROR;
    source->time = now;
    lvp_tick(source->model, now);
    return LVP_OK;
}
